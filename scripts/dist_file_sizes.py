#!/usr/bin/env python3
"""The size of each file a publish uploads, against the publish scripts' per-file limit, before the publish runs.

  scripts/dist_file_sizes.py [--from SCRIPT] [--warn-percent 80] FILE...      (or NAME=FILE to print a different name)

The limit is read, never typed here: MAX_MB (and INSTALLER_MAX_MB for OkaySpace-Setup.exe) from the environment, else the
default in the publish script that will upload the files (--from; scripts/publish-supabase-dev.sh when not given, release.yml
passes scripts/publish-supabase.sh), from its line MAX_MB="${MAX_MB:-N}", so a raised limit there is the limit here too.
A file over WARN-PERCENT of its limit is a warning (a GitHub ::warning when GITHUB_ACTIONS is set); a file over the limit is
an error and the exit status is 1, the same refusal publish-supabase-dev.sh and publish-supabase.sh would give later (the
installer over INSTALLER_MAX_MB is only a warning: the publish scripts leave it out and go on).

For a Windows program it also prints how much of the file is the COFF symbol table and DWARF debug sections (neither is loaded
when the program runs): the room a strip would win. The MinGW build keeps the symbol table on purpose (the crash handler's
dbghelp names functions from it, docs/online/crash_reports.md), so this only reports it.

MB here is 1048576 bytes, as in the publish scripts. Written for this repository from the PE/COFF file layout (Microsoft's
"PE Format" page: the COFF file header, the section table, the symbol table of 18-byte records followed by the string table
whose first 4 bytes are its length, and "/n" section names that point into it). Standard library only.
"""
import os, re, struct, sys

MB = 1048576
HERE = os.path.dirname(os.path.abspath(__file__))
PUBLISH = [os.path.join(HERE, 'publish-supabase-dev.sh')]   # (a list so --from can replace it)
INSTALLER = 'OkaySpace-Setup.exe'


def limit_mb(var):
    """The limit in MB: the environment variable, else the publish script's default."""
    v = os.environ.get(var, '').strip()
    if not v:
        try:
            with open(PUBLISH[0], encoding='utf-8') as f:
                m = re.search(r'^' + var + r'="\$\{' + var + r':-([0-9]+)\}"', f.read(), re.M)
        except OSError:
            m = None
        if not m:
            raise SystemExit('dist_file_sizes: %s is not set and %s has no %s="${%s:-N}" line' % (var, PUBLISH[0], var, var))
        v = m.group(1)
    if not v.isdigit() or int(v) < 1:
        raise SystemExit('dist_file_sizes: %s must be a whole number of MB (got %r)' % (var, v))
    return int(v)


def pe_parts(path):
    """(symbol table bytes, debug section bytes) of a PE file, or None when it is not one."""
    try:
        with open(path, 'rb') as f:
            head = f.read(4096)
            if head[:2] != b'MZ' or len(head) < 0x40:
                return None
            pe = struct.unpack_from('<I', head, 0x3C)[0]
            f.seek(pe)
            coff = f.read(24)
            if len(coff) < 24 or coff[:4] != b'PE\0\0':
                return None
            nsec, _, symptr, nsym, optsize = struct.unpack_from('<HIIIH', coff, 6)
            strtab = b''
            symbytes = 0
            if symptr and nsym:
                f.seek(symptr + nsym * 18)
                raw = f.read(4)
                strsize = struct.unpack('<I', raw)[0] if len(raw) == 4 else 0
                symbytes = nsym * 18 + strsize
                f.seek(symptr + nsym * 18)
                strtab = f.read(strsize)
            f.seek(pe + 24 + optsize)
            table = f.read(40 * nsec)
    except OSError:
        return None
    debug = 0
    for i in range(len(table) // 40):
        name = table[i * 40:i * 40 + 8].rstrip(b'\0')
        if name.startswith(b'/') and name[1:].isdigit():
            off = int(name[1:])
            end = strtab.find(b'\0', off)
            name = strtab[off:end if end >= 0 else len(strtab)]
        if name.startswith(b'.debug'):
            debug += struct.unpack_from('<I', table, i * 40 + 16)[0]   # SizeOfRawData: its bytes in the file
    return symbytes, debug


def main(argv):
    warn_pct = 80
    files = []
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == '--warn-percent' and i + 1 < len(argv):
            warn_pct = int(argv[i + 1]); i += 2; continue
        if a == '--from' and i + 1 < len(argv):
            PUBLISH[0] = argv[i + 1]; i += 2; continue
        if a.startswith('--warn-percent='):
            warn_pct = int(a.split('=', 1)[1]); i += 1; continue
        if a.startswith('-'):
            raise SystemExit(__doc__)
        name, path = a.split('=', 1) if '=' in a and not os.path.exists(a) else (os.path.basename(a), a)
        files.append((name, path))
        i += 1
    if not files or not 1 <= warn_pct <= 100:
        raise SystemExit(__doc__)
    gha = bool(os.environ.get('GITHUB_ACTIONS'))
    limits = {'': limit_mb('MAX_MB')}
    if any(n == INSTALLER for n, _ in files):
        limits[INSTALLER] = limit_mb('INSTALLER_MAX_MB')
    over = 0
    print('%-28s %9s %7s %11s %11s' % ('file', 'MB', 'limit', 'symbols MB', 'debug MB'))
    for name, path in files:
        if not os.path.isfile(path):
            print('dist_file_sizes: %s is missing' % path, file=sys.stderr)
            over += 1
            continue
        size = os.path.getsize(path)
        lim = limits.get(name, limits[''])
        parts = pe_parts(path)
        sym, dbg = ('%.1f' % (parts[0] / MB), '%.1f' % (parts[1] / MB)) if parts else ('-', '-')
        print('%-28s %9.2f %7d %11s %11s' % (name, size / MB, lim, sym, dbg))
        pct = 100.0 * size / (lim * MB)
        if size > lim * MB and name == INSTALLER:
            # The publish goes on without the installer (the launcher offers Repair instead), so this is a warning, as it is there.
            print(('::warning title=Installer over its limit::' if gha else 'WARNING: ') +
                  '%s is %.2f MB, over its %d MB limit: the publish leaves it out' % (name, size / MB, lim))
        elif size > lim * MB:
            over += 1
            print(('::error title=File over the upload limit::' if gha else 'ERROR: ') +
                  '%s is %.2f MB, over the %d MB per-file limit of the publish scripts: the publish would refuse it' % (name, size / MB, lim))
        elif pct >= warn_pct:
            msg = '%s is %.2f MB, %.0f%% of the %d MB per-file limit' % (name, size / MB, pct, lim)
            if parts and parts[0]:
                msg += ' (%.1f MB of it is the symbol table)' % (parts[0] / MB)
            print(('::warning title=File near the upload limit::' if gha else 'WARNING: ') + msg)
    return 1 if over else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
