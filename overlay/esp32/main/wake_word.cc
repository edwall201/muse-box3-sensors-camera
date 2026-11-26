// SPDX-License-Identifier: Apache-2.0
/* Wake word: a microWakeWord streaming model on the idle microphone audio.
 * A detection starts a call the way the call button does.
 *
 * The feature settings, the int8 input scaling and the sliding-window
 * decision follow ESPHome's micro_wake_word component, which the models in
 * esphome/micro-wake-word-models and microWakeWord's training target. */
#include <algorithm>
#include <cstring>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "frontend.h"
#include "frontend_util.h"
#include "sdkconfig.h"
#include "tensorflow/lite/micro/micro_allocator.h"
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "tensorflow/lite/micro/micro_resource_variable.h"
#include "tensorflow/lite/schema/schema_generated.h"
#include "wake_word.h"

extern "C" {
#include "muse_input.h"
#include "muse_menu.h"
}

extern const uint8_t model_start[] asm("_binary_wake_word_model_tflite_start");

namespace {

constexpr const char *TAG = "wake_word";
constexpr int SAMPLE_RATE = 16000;
constexpr int FEATURES = 40;
constexpr int STEP_MS = 10;
constexpr size_t TENSOR_ARENA = 32 * 1024;
constexpr size_t VARIABLE_ARENA = 1024;
constexpr size_t AUDIO_BUFFER_BYTES = SAMPLE_RATE * 2 / 2;   // 0.5 s of 16 kHz mono
constexpr int IGNORE_AFTER_RESET = 100;                      // 1 s of features
constexpr int WINDOW = CONFIG_HOMEHUB_BOX3_WAKE_WORD_WINDOW;
constexpr int CUTOFF = CONFIG_HOMEHUB_BOX3_WAKE_WORD_CUTOFF;

StreamBufferHandle_t s_audio;
FrontendState s_frontend;
tflite::MicroInterpreter *s_interpreter;
uint8_t s_recent[WINDOW];
int s_recent_at;
int s_ignore;
int s_stride_step;

void *psram(size_t size)
{
    return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

bool setup_frontend()
{
    FrontendConfig config;
    config.window.size_ms = 30;
    config.window.step_size_ms = STEP_MS;
    config.filterbank.num_channels = FEATURES;
    config.filterbank.lower_band_limit = 125.0;
    config.filterbank.upper_band_limit = 7500.0;
    config.noise_reduction.smoothing_bits = 10;
    config.noise_reduction.even_smoothing = 0.025;
    config.noise_reduction.odd_smoothing = 0.06;
    config.noise_reduction.min_signal_remaining = 0.05;
    config.pcan_gain_control.enable_pcan = 1;
    config.pcan_gain_control.strength = 0.95;
    config.pcan_gain_control.offset = 80.0;
    config.pcan_gain_control.gain_bits = 21;
    config.log_scale.enable_log = 1;
    config.log_scale.scale_shift = 6;
    return FrontendPopulateState(&config, &s_frontend, SAMPLE_RATE);
}

bool setup_model()
{
    static tflite::MicroMutableOpResolver<20> ops;
    if (ops.AddCallOnce() != kTfLiteOk || ops.AddVarHandle() != kTfLiteOk || ops.AddReshape() != kTfLiteOk ||
        ops.AddReadVariable() != kTfLiteOk || ops.AddStridedSlice() != kTfLiteOk ||
        ops.AddConcatenation() != kTfLiteOk || ops.AddAssignVariable() != kTfLiteOk ||
        ops.AddConv2D() != kTfLiteOk || ops.AddMul() != kTfLiteOk || ops.AddAdd() != kTfLiteOk ||
        ops.AddMean() != kTfLiteOk || ops.AddFullyConnected() != kTfLiteOk || ops.AddLogistic() != kTfLiteOk ||
        ops.AddQuantize() != kTfLiteOk || ops.AddDepthwiseConv2D() != kTfLiteOk ||
        ops.AddAveragePool2D() != kTfLiteOk || ops.AddMaxPool2D() != kTfLiteOk || ops.AddPad() != kTfLiteOk ||
        ops.AddPack() != kTfLiteOk || ops.AddSplitV() != kTfLiteOk) {
        return false;
    }
    const tflite::Model *model = tflite::GetModel(model_start);
    if (model->version() != TFLITE_SCHEMA_VERSION) return false;
    auto *tensor_arena = static_cast<uint8_t *>(psram(TENSOR_ARENA));
    auto *variable_arena = static_cast<uint8_t *>(psram(VARIABLE_ARENA));
    if (!tensor_arena || !variable_arena) return false;
    tflite::MicroAllocator *allocator = tflite::MicroAllocator::Create(variable_arena, VARIABLE_ARENA);
    tflite::MicroResourceVariables *variables = tflite::MicroResourceVariables::Create(allocator, 20);
    void *place = psram(sizeof(tflite::MicroInterpreter));
    if (!place) return false;
    s_interpreter = new (place) tflite::MicroInterpreter(model, ops, tensor_arena, TENSOR_ARENA, variables);
    if (s_interpreter->AllocateTensors() != kTfLiteOk) return false;
    TfLiteTensor *input = s_interpreter->input(0);
    TfLiteTensor *output = s_interpreter->output(0);
    if (input->dims->size != 3 || input->dims->data[0] != 1 || input->dims->data[2] != FEATURES ||
        input->type != kTfLiteInt8 || output->type != kTfLiteUInt8) {
        ESP_LOGE(TAG, "the model's input or output is not a microWakeWord streaming model's");
        return false;
    }
    ESP_LOGI(TAG, "model ready: stride %d, tensor arena %u of %u bytes used", input->dims->data[1],
             (unsigned)s_interpreter->arena_used_bytes(), (unsigned)TENSOR_ARENA);
    return true;
}

void reset_probabilities()
{
    std::memset(s_recent, 0, sizeof(s_recent));
    s_ignore = -IGNORE_AFTER_RESET;
}

/* One feature slice in; true once the sliding window says the word was heard. */
bool infer(const int8_t features[FEATURES], uint8_t *average)
{
    TfLiteTensor *input = s_interpreter->input(0);
    int stride = input->dims->data[1];
    s_stride_step %= stride;
    std::memcpy(input->data.int8 + FEATURES * s_stride_step, features, FEATURES);
    if (++s_stride_step >= stride) {
        if (s_interpreter->Invoke() != kTfLiteOk) return false;
        s_recent_at = (s_recent_at + 1) % WINDOW;
        s_recent[s_recent_at] = s_interpreter->output(0)->data.uint8[0];
    }
    if (s_recent[s_recent_at] < CUTOFF) s_ignore = std::min(s_ignore + 1, 0);
    if (s_ignore < 0) return false;
    unsigned sum = 0;
    for (uint8_t p : s_recent) sum += p;
    *average = sum / WINDOW;
    return sum > (unsigned)CUTOFF * WINDOW;
}

void wake_task(void *)
{
    constexpr size_t STEP = SAMPLE_RATE * STEP_MS / 1000;
    int16_t samples[STEP];
    int8_t features[FEATURES];
    int64_t stats_at = 0;
    unsigned slices = 0;
    uint8_t loudest = 0;
    reset_probabilities();
    for (;;) {
        size_t got = 0;
        while (got < sizeof(samples)) {
            got += xStreamBufferReceive(s_audio, reinterpret_cast<uint8_t *>(samples) + got, sizeof(samples) - got,
                                        portMAX_DELAY);
        }
        size_t offset = 0;
        while (offset < STEP) {
            size_t read = 0;
            FrontendOutput out = FrontendProcessSamples(&s_frontend, samples + offset, STEP - offset, &read);
            offset += read;
            if (!out.size) continue;
            for (size_t i = 0; i < out.size; i++) {
                // Matches training: input = feature * 256 / (25.6 * 26.0) - 128.
                int32_t v = ((int32_t)out.values[i] * 256 + 333) / 666 - 128;
                features[i] = (int8_t)std::clamp<int32_t>(v, -128, 127);
            }
            uint8_t average = 0;
            bool heard = infer(features, &average);
            slices++;
            loudest = std::max(loudest, s_recent[s_recent_at]);
            if (heard && !muse_menu_is_open()) {
                ESP_LOGI(TAG, "heard the wake word (mean probability %.2f): starting a call", average / 255.0);
                muse_input_touch_talk(true);
                muse_input_touch_talk(false);
                reset_probabilities();
                FrontendReset(&s_frontend);
                xStreamBufferReset(s_audio);
            }
        }
        /* Near misses help tune the cutoff; quiet rooms log nothing. */
        int64_t now = esp_timer_get_time();
        if (now - stats_at > 10000000) {
            if (loudest >= 128) {
                ESP_LOGI(TAG, "%u feature slices in %lld ms, highest probability %.2f", slices,
                         (long long)(now - stats_at) / 1000, loudest / 255.0);
            }
            stats_at = now;
            slices = 0;
            loudest = 0;
        }
    }
}

}  // namespace

/* Called by the voice task with each 20 ms of idle audio: never blocks.
 * Whole chunks only: a partial write would shift every later sample. */
extern "C" void muse_voice_idle_audio(const int16_t *pcm, size_t frames)
{
    size_t bytes = frames * sizeof(*pcm);
    if (s_audio && xStreamBufferSpacesAvailable(s_audio) >= bytes) xStreamBufferSend(s_audio, pcm, bytes, 0);
}

void wake_word_start(void)
{
    size_t internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    /* Send even small plain mallocs (the feature frontend's and TFLite's) to
     * PSRAM while setting up: internal RAM is what the voice session needs. */
    heap_caps_malloc_extmem_enable(0);
    bool ready = setup_frontend() && setup_model();
    heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
    if (!ready) {
        ESP_LOGE(TAG, "could not set up the wake word model");
        return;
    }
    s_audio = xStreamBufferCreateWithCaps(AUDIO_BUFFER_BYTES, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_audio || xTaskCreateWithCaps(wake_task, "wake_word", 8192, nullptr, 4, nullptr,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "could not start the wake word task");
        return;
    }
    ESP_LOGI(TAG, "listening (cutoff %d/255, window %d), internal RAM used %d bytes", CUTOFF, WINDOW,
             (int)(internal - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
}
