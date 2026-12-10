# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

"""Read COM11 flash/security metadata. Never writes flash or eFuses."""
import json
from pathlib import Path
import esptool

directory = Path(r"\\wsl.localhost\Ubuntu\tmp\stackforce-device-backup")
esp = esptool.detect_chip("COM11", baud=460800, connect_mode="usb_reset")
try:
    result = {
        "port": "COM11",
        "chip": esp.CHIP_NAME,
        "description": esp.get_chip_description(),
        "mac": ":".join(f"{b:02x}" for b in esp.read_mac()),
        "features": esp.get_chip_features(),
        "secure_boot_enabled": bool(esp.get_secure_boot_enabled()),
        "flash_encryption_enabled": bool(esp.get_flash_encryption_enabled()),
    }
    security = esp.get_security_info()
    result["security_flags"] = security.get("flags")
    esp = esp.run_stub()
    flash_id = esp.flash_id()
    result["flash_jedec_id"] = f"0x{flash_id:06x}"
    capacity_code = (flash_id >> 16) & 0xff
    result["flash_size_bytes"] = 1 << capacity_code if 16 <= capacity_code <= 30 else None
    (directory / "compatibility-flash-header.bin").write_bytes(esp.read_flash(0, 0x10000))
    (directory / "hardware-compatibility.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result, indent=2))
finally:
    esp.hard_reset()
    esp._port.close()
