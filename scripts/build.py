#!/usr/bin/env python3
"""Build the complete BOX-3 profile without placing credentials in source."""
import argparse
import getpass
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

from prepare import ROOT, UPSTREAM, prepare


def private_write(path, text):
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    descriptor = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(descriptor, "w") as stream:
        stream.write(text)
    path.chmod(0o600)


def idf_command():
    """idf.py as a command list, or None when ESP-IDF is not activated.

    On Windows, shutil.which finds ESP-IDF's idf.py.exe launcher, which
    returned success without building when run from this script. Run IDF's
    idf.py with the Python of the activated ESP-IDF environment instead.
    """
    if os.name == "nt" and os.environ.get("IDF_PATH"):
        script = Path(os.environ["IDF_PATH"]) / "tools" / "idf.py"
        env = os.environ.get("IDF_PYTHON_ENV_PATH")
        python = Path(env) / "Scripts" / "python.exe" if env else None
        if script.is_file():
            return [str(python) if python and python.is_file() else sys.executable, str(script)]
    found = shutil.which("idf.py")
    return [found] if found else None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compile-only", action="store_true", help="skip the SDK token prompt")
    args = parser.parse_args()
    idf = idf_command()
    if not idf:
        raise SystemExit("Activate ESP-IDF " + UPSTREAM["esp_idf"] + " first.")
    version = subprocess.check_output([*idf, "--version"], text=True).strip()
    if not re.search(r"\bv6\.0\.3(?:\b|[-+])", version):
        raise SystemExit("Expected ESP-IDF v6.0.3; found " + version)

    sdk = prepare() / "esp32"
    build = sdk / "build-box3"
    token_file = ROOT / ".secrets/sdkconfig.token"
    token = os.environ.get("GADGET_SDK_TOKEN", "").strip()
    if not token and not token_file.exists() and not args.compile_only:
        token = getpass.getpass("Muse SDK token (input hidden): ").strip()
    if token:
        if not re.fullmatch(r"mgst_[A-Za-z0-9_.-]+", token):
            raise SystemExit("Invalid SDK token format.")
        line = "CONFIG_GADGET_SDK_TOKEN=" + json.dumps(token)
        private_write(token_file, line + "\n")
        generated = build / "sdkconfig"
        if generated.exists():
            current = generated.read_text()
            current = re.sub(r"^CONFIG_GADGET_SDK_TOKEN=.*$", line, current, flags=re.M)
            if line not in current:
                current += "\n" + line + "\n"
            private_write(generated, current)
    if not args.compile_only and not token_file.exists():
        raise SystemExit("A Muse SDK token is required for pairing.")

    defaults = [sdk / "sdkconfig.defaults", sdk / "devices/sdkconfig.muse"]
    defaults += [sdk / ("devices/sdkconfig.muse-espressif-box-3" + suffix)
                 for suffix in ["", "-dht11", "-voice", "-call-button", "-grove-camera",
                                "-wakeword", "-presence", "-light", "-l298n"]]
    if token_file.exists():
        defaults.append(token_file)
    command = [*idf, "-B", str(build), "-DIDF_TARGET=esp32s3",
               "-DSDKCONFIG=" + str(build / "sdkconfig"),
               "-DSDKCONFIG_DEFAULTS=" + ";".join(map(str, defaults))]
    fingerprint = (sdk.parent / ".box3-profile.sha256").read_bytes()
    configured = build / ".box3-configured-profile.sha256"
    # Reused build directories can otherwise compile new sources against an
    # old sdkconfig without processing newly introduced Kconfig options.
    if not configured.exists() or configured.read_bytes() != fingerprint:
        subprocess.run([*command, "reconfigure"], cwd=sdk, check=True)
    subprocess.run([*command, "build"], cwd=sdk, check=True)
    config = (build / "sdkconfig").read_text()
    for line in ["CONFIG_HOMEHUB_DHT_SENSOR=y", "CONFIG_HOMEHUB_BOX3_CALL_BUTTON=y",
                 "CONFIG_HOMEHUB_BOX3_GROVE_CAMERA=y", "CONFIG_MUSE_REALTIME_VOICE=y",
                 "CONFIG_HOMEHUB_BOX3_WAKE_WORD=y",
                 "CONFIG_HOMEHUB_BOX3_PRESENCE=y", "CONFIG_HOMEHUB_BOX3_PRESENCE_GREET=y",
                 "CONFIG_HOMEHUB_BOX3_PRESENCE_NOTIFY=y", "CONFIG_HOMEHUB_BOX3_WEB=y",
                 "CONFIG_HOMEHUB_BOX3_L298N=y",
                 "CONFIG_HOMEHUB_BOX3_PERSON_FOLLOW=y",
                 "CONFIG_LWIP_MAX_SOCKETS=16",
                 "CONFIG_ESP_WIFI_STATIC_TX_BUFFER_NUM=4",
                 "CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=0",
                 "CONFIG_HOMEHUB_DMA_RESERVE_KB=64",
                 "CONFIG_ESP_TLS_CLIENT_SESSION_TICKETS=y"]:
        if line not in config.splitlines():
            raise SystemExit("Profile setting was not applied: " + line)
    (build / "sdkconfig").chmod(0o600)
    configured.write_bytes(fingerprint)
    print("BOX-3 firmware:", build / "muse-gadget.bin")


if __name__ == "__main__":
    main()
