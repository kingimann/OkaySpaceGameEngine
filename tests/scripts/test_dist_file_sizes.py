#!/usr/bin/env python3
"""scripts/dist_file_sizes.py on made-up PE files. Usage: test_dist_file_sizes.py <dist_file_sizes.py>"""
import os, struct, subprocess, sys, tempfile

SCRIPT = os.path.abspath(sys.argv[1])
MB = 1048576


def fake_pe(path, size, nsym=3):
    """A file with the PE/COFF headers the script reads: one section named "/4" (".debug_info" in the string table) of 1000
    bytes, a symbol table of nsym records and its string table, padded with zeros to size bytes."""
    strtab = b'.debug_info\0'
    strtab = struct.pack('<I', 4 + len(strtab)) + strtab
    sym_at = 0x200
    head = bytearray(sym_at)
    head[0:2] = b'MZ'
    struct.pack_into('<I', head, 0x3C, 0x40)
    head[0x40:0x44] = b'PE\0\0'
    struct.pack_into('<HHIIIHH', head, 0x44, 0x8664, 1, 0, sym_at, nsym, 0, 0x22)
    sec = 0x40 + 24
    head[sec:sec + 8] = b'/4'.ljust(8, b'\0')
    struct.pack_into('<I', head, sec + 16, 1000)
    body = bytes(head) + b'\0' * (18 * nsym) + strtab
    with open(path, 'wb') as f:
        f.write(body + b'\0' * (size - len(body)))


def run(args, **env):
    e = {k: v for k, v in os.environ.items() if k not in ('MAX_MB', 'INSTALLER_MAX_MB', 'GITHUB_ACTIONS')}
    e.update(env)
    p = subprocess.run([sys.executable, '-I', SCRIPT] + args, capture_output=True, text=True, env=e)
    return p.returncode, p.stdout + p.stderr


def check(cond, what, out):
    if not cond:
        print('FAIL: ' + what + '\n' + out)
        sys.exit(1)


with tempfile.TemporaryDirectory() as d:
    small, near, big, setup = (os.path.join(d, n) for n in ('small.exe', 'near.exe', 'big.exe', 'OkaySpace-Setup.exe'))
    fake_pe(small, MB // 2)
    fake_pe(near, MB * 9 // 10)
    fake_pe(big, MB + 1)
    fake_pe(setup, MB + 1)

    rc, out = run([small], MAX_MB='1')
    check(rc == 0 and 'WARNING' not in out and 'ERROR' not in out, 'a small file passes quietly', out)
    # 3 symbols of 18 bytes and a 16-byte string table = 70 bytes; the debug section's 1000 bytes; both printed in MB.
    check('small.exe' in out and '0.50' in out, 'the size is printed', out)

    rc, out = run([near], MAX_MB='1')
    check(rc == 0 and 'WARNING: near.exe' in out and '90%' in out, 'a file at 90% of the limit warns', out)
    rc, out = run(['--warn-percent', '95', near], MAX_MB='1')
    check(rc == 0 and 'WARNING' not in out, '--warn-percent moves the warning', out)

    rc, out = run([small, big], MAX_MB='1')
    check(rc == 1 and 'ERROR: big.exe' in out, 'a file over the limit fails', out)
    rc, out = run(['Editor.exe=' + big], MAX_MB='1', GITHUB_ACTIONS='true')
    check(rc == 1 and '::error' in out and 'Editor.exe' in out, 'NAME=FILE and the GitHub annotation', out)

    rc, out = run([setup], MAX_MB='5', INSTALLER_MAX_MB='1')
    check(rc == 0 and 'leaves it out' in out, 'the installer over its own limit only warns', out)

    # No MAX_MB: the default comes from the publish script named by --from.
    pub = os.path.join(d, 'publish.sh')
    with open(pub, 'w') as f:
        f.write('MAX_MB="${MAX_MB:-1}"   # a comment\nINSTALLER_MAX_MB="${INSTALLER_MAX_MB:-3}"\n')
    rc, out = run(['--from', pub, big])
    check(rc == 1 and 'over the 1 MB' in out, 'the limit is read from the publish script', out)
    with open(pub, 'w') as f:
        f.write('# no limit line\n')
    rc, out = run(['--from', pub, small])
    check(rc != 0 and 'has no MAX_MB' in out, 'a script with no limit line is an error, not a guess', out)

    # The repository's own publish script has the line (so the workflows' default works).
    rc, out = run([small])
    check(rc == 0 and 'limit' in out, "the default limit is read from scripts/publish-supabase-dev.sh", out)

    # The symbol table and debug bytes: a bigger symbol table shows up in the table.
    fake_pe(near, MB * 9 // 10, nsym=40000)   # 720000 bytes of symbols, about 0.7 MB
    rc, out = run([near], MAX_MB='1')
    check('0.7' in out and 'symbol table' in out, 'the symbol table share is reported', out)

print('dist_file_sizes: all checks passed')
