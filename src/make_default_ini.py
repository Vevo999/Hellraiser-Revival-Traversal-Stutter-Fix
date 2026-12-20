# Generates default_ini.h (embedded fallback ini) from the public HellraiserStutterFix.ini.
# Usage: python3 make_default_ini.py ../mod/Hellraiser/Binaries/Win64/HellraiserStutterFix.ini default_ini.h
import sys
data = open(sys.argv[1], "rb").read()
with open(sys.argv[2], "w") as f:
    f.write("static const unsigned char default_ini[] = {\n")
    for i in range(0, len(data), 20):
        f.write("  " + ",".join(str(b) for b in data[i:i+20]) + ",\n")
    f.write("};\nstatic const unsigned int default_ini_len = %d;\n" % len(data))
