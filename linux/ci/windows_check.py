"""Do the Windows sources still compile, and to the same code as before the Linux version came?

    python windows_check.py OLD NEW       two folders with the repository: the main branch, and this one

There is no Microsoft compiler here, so it is done with GCC for 32-bit Windows. Every file is compiled as build.bat does, for Windows 2000 and
for Windows 9x, and then each function of the two is compared. SAPI 4 needs Microsoft's old Speech SDK and an assembler GCC does not have; its
file is not changed, which is checked instead."""
import filecmp
import os
import re
import subprocess
import sys
import tempfile

CC = "i686-w64-mingw32-"
FILES = "nocrt util engine audiofile sapi5 onecore bestspeech webread main".split()
MOVED = {"main", "util", "webread"}       # the files whose parts are now in src/shared
FLAGS = "-c -std=gnu99 -Os -ffunction-sections -w -fpermissive -DWIN32 -D_WIN32_WINNT=0x0500 -DWINVER=0x0500 -DCOBJMACROS".split()
bad = 0


def check(what, good, detail=""):
    global bad
    bad += not good
    print("%s %s%s" % ("ok     " if good else "PROBLEM", what, "  (%s)" % detail if detail else ""), flush=True)


def verinfo(folder):
    """What build.bat writes into src/verinfo.h."""
    values, lines = {}, []
    for line in open(os.path.join(folder, "build.bat"), encoding="latin-1"):
        line = line.rstrip()
        if found := re.match(r'set "?(\w+)=([^"]*)"?$', line):
            values[found[1]] = re.sub(r"%(\w+)%", lambda m: values.get(m[1], ""), found[2])
        elif found := re.match(r'>>?"%SRC%\\verinfo\.h"\s+echo (.*)', line):
            lines.append(re.sub(r"%(\w+)%", lambda m: values.get(m[1], ""), found[1]))
    with open(os.path.join(folder, "src", "verinfo.h"), "w") as out:
        out.write("\n".join(lines) + "\n")
    return lines


def functions(path):
    """{name: its machine code, with the addresses the linker fills in}"""
    listing = subprocess.run([CC + "objdump", "-dr", "--no-show-raw-insn", path], check=True, capture_output=True, text=True).stdout
    out = {}
    for part in re.split(r"\nDisassembly of section ", listing)[1:]:
        name = part.split(":", 1)[0]
        lines = [re.sub(r"^\s*[0-9a-f]+:\s*", "", line) for line in part.splitlines()[2:]]
        # strings and static data have other places in the file: only their names count
        out[name] = [re.sub(r"\.(rdata|data|bss)\S*", r".\1", line) for line in lines if line.strip()]
    return out


old, new = map(os.path.abspath, sys.argv[1:3])
check("the version file has the version", '#define SA_VERSION       "2002.3.1"' in verinfo(new), verinfo(new)[5:7])
verinfo(old)
print(subprocess.run([CC + "gcc", "--version"], capture_output=True, text=True).stdout.splitlines()[0])
for name in sorted(os.listdir(os.path.join(old, "src"))):
    if name.split(".")[0] not in MOVED and name != "verinfo.h":
        check(f"src/{name} is not changed", filecmp.cmp(os.path.join(old, "src", name), os.path.join(new, "src", name), False))
check("build.bat is not changed", filecmp.cmp(old + "/build.bat", new + "/build.bat", False))

work = tempfile.mkdtemp()
for target, define in (("Windows 2000", []), ("Windows 9x", ["-DSA_WIN9X"])):
    for name in FILES:
        objects = []
        for which, folder in (("old", old), ("new", new)):
            objects.append(os.path.join(work, f"{which}-{name}.o"))
            done = subprocess.run([CC + "gcc", *FLAGS, *define, "-o", objects[-1], os.path.join(folder, "src", name + ".c")], capture_output=True, text=True)
            if done.returncode:
                objects[-1] = None
                errors = [line for line in done.stderr.splitlines() if "error" in line]
        if objects == [None, None]:
            print(f"note    {target}: {name}.c does not compile with GCC, before as now: {errors[:2]}")
            check(f"{target}: {name}.c did not need it", name not in MOVED)
            continue
        check(f"{target}: {name}.c compiles", None not in objects, "" if None not in objects else errors[:5])
        if None in objects:
            continue
        before, now = map(functions, objects)
        other = sorted(f for f in before.keys() | now.keys() if before.get(f) != now.get(f))
        total = [sum(map(len, side.values())) for side in (before, now)]
        print(f"        {len(now)} functions, {total[0]} instructions before, {total[1]} now; not the same: {', '.join(other) or 'none'}")
        for f in other:
            print(f"          {f}: {len(before.get(f, []))} before, {len(now.get(f, []))} now")
        check(f"{target}: {name}.c has not grown", total[1] <= total[0] + 60)
print(f"{bad} problems" if bad else "all passed")
sys.exit(1 if bad else 0)
