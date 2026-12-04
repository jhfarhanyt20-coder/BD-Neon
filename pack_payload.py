"""Pack everything BD Neon installs into app/payload.bin (embedded in BDNeon-Setup.exe).

Format: b"BDNP" | u32 count | entries: u16 path_len | path (UTF-16LE) | u32 size | data
Paths are relative to the install folder. .theme files hold INSTALL_TOKEN where the real
install folder goes; the setup fills it in.
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.join(HERE, "app")
DIST = os.path.join(HERE, "dist")
INSTALL_TOKEN = "%BDNEON_DIR%"


def main():
    dll = sys.argv[1]  # e.g. neonhook_v19.dll
    dll32 = sys.argv[2] if len(sys.argv) > 2 else None  # e.g. neonhook32_v19.dll (32-bit apps)
    real_install = os.path.join(os.environ["LOCALAPPDATA"], "Microsoft", "Windows", "Themes", "NeonBlack")
    entries = []
    entries.append(("BDNeon.exe", open(os.path.join(APP, "BDNeon.exe"), "rb").read()))
    entries.append((dll, open(os.path.join(APP, dll), "rb").read()))
    if dll32:
        entries.append(("BDNeon32.exe", open(os.path.join(APP, "BDNeon32.exe"), "rb").read()))
        entries.append((dll32, open(os.path.join(APP, dll32), "rb").read()))
    themes = os.path.join(DIST, "themes")
    for root, _, files in os.walk(themes):
        for f in files:
            full = os.path.join(root, f)
            rel = os.path.relpath(full, DIST)
            data = open(full, "rb").read()
            if f.endswith(".theme"):
                text = data.decode("utf-16")
                text = text.replace(real_install, INSTALL_TOKEN)
                data = text.encode("utf-16")
            entries.append((rel, data))
    out = bytearray(b"BDNP" + struct.pack("<I", len(entries)))
    for path, data in entries:
        p = path.replace("/", "\\").encode("utf-16-le")
        out += struct.pack("<H", len(p)) + p + struct.pack("<I", len(data)) + data
    with open(os.path.join(APP, "payload.bin"), "wb") as f:
        f.write(out)
    print(f"packed {len(entries)} files, {len(out) / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
