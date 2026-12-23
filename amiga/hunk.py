"""Turns a fully linked m68k ELF (ld -q -Ttext=0) into an AmigaDOS program: hunk.py READELF OBJCOPY in.elf out"""
import re, struct, subprocess, sys
readelf, objcopy, elf, out = sys.argv[1:]
subprocess.run([objcopy, "-O", "binary", "--set-section-flags", ".bss=alloc,load,contents", elf, out], check=True)
if not re.search(r"Entry point address:\s+0x0\n", subprocess.run([readelf, "-hW", elf], capture_output=True, text=True, check=True).stdout):
    sys.exit("_start must come first: AmigaDOS enters at the first byte")
code = open(out, "rb").read()
code += bytes(-len(code) % 4)
relocs = []
for line in subprocess.run([readelf, "-rW", elf], capture_output=True, text=True, check=True).stdout.splitlines():
    m = re.match(r"([0-9a-f]{8})\s+[0-9a-f]+\s+(R_68K_\w+)", line)
    if m and m[2] == "R_68K_32": relocs.append(int(m[1], 16))
    elif m and not m[2].startswith("R_68K_PC"): sys.exit("cannot relocate " + m[2])
words = [0x3F3, 0, 1, 0, 0, len(code) // 4, 0x3E9, len(code) // 4]
with open(out, "wb") as f:
    f.write(struct.pack(">8I", *words) + code)
    f.write(struct.pack(f">{len(relocs) + 5}I", 0x3EC, len(relocs), 0, *relocs, 0, 0x3F2))
