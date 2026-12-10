#!/usr/bin/env python3
"""Run the host harnesses covering the BOX-3 profile and integration."""
import os
import platform
import shlex
import subprocess
import sys

from prepare import prepare


def main():
    sdk = prepare() / "esp32"
    if not (sdk / "managed_components/espressif__cjson/cJSON/cJSON.c").is_file():
        raise SystemExit("Run scripts/build.py first to install the managed dependencies.")
    env = os.environ.copy()
    env["PYTHONPATH"] = str(sdk / "tests") + os.pathsep + env.get("PYTHONPATH", "")
    if platform.system() == "Darwin":
        compiler = shlex.split(env.get("CC", "cc"))
        env["CC"] = shlex.join(compiler + ["-Wno-deprecated-declarations",
                                         "-Wno-unused-command-line-argument"])
    modules = ["test_box3_device", "test_grove_camera", "test_distance_sensor", "test_l298n_motor", "test_person_follow", "test_camera", "test_link_dht_sensor",
               "test_call_button", "test_wake_word", "test_link_ota",
               "test_link_transport_contract", "test_link_diagnostic_log",
               "test_dma_reserve_config", "test_link_tls_resume", "test_muse_chat_session",
               "test_web_console", "test_light"]
    subprocess.run([sys.executable, "-m", "unittest", *modules, "-v"],
                   cwd=sdk, env=env, check=True)


if __name__ == "__main__":
    main()
