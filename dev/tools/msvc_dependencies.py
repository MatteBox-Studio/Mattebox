"""Normalize localized /showIncludes records before Ninja consumes compiler output."""
import subprocess
import sys
import os
from build_environment import background_process_options

PREFIX = b'Note: including file: '


def normalized(line, prefix, encoding=None):
    for codec in dict.fromkeys(('utf-8', encoding or 'mbcs')):
        try:
            text = line.decode(codec)
        except (UnicodeError, LookupError):
            continue
        if text.startswith(prefix):
            return PREFIX + text[len(prefix):].encode('utf-8')
    return line


def main():
    prefix, *command = sys.argv[1:]
    if os.name == 'nt' and not os.environ.get('INCLUDE'):
        print('MSVC environment is not initialized. Use dev/tools/build_windows.cmd or dev/tools/validate_frame.py.', file=sys.stderr)
        return 1
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          **background_process_options()) as process:
        for line in process.stdout:
            sys.stdout.buffer.write(normalized(line, prefix))
            sys.stdout.buffer.flush()
        return process.wait()


if __name__ == '__main__':
    raise SystemExit(main())
