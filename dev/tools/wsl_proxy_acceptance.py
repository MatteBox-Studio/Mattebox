"""Run WSL acceptance through the existing Windows loopback upstream proxy only.

No firewall, system proxy, external listener, credentials or direct route is
created. Each bounded WSL connection owns one binary stdio forwarding child.
"""
import argparse
import contextlib
import os
from pathlib import Path
import socket
import subprocess
import sys
import threading


def windows_stdio():
    import msvcrt
    msvcrt.setmode(sys.stdin.fileno(), os.O_BINARY)
    msvcrt.setmode(sys.stdout.fileno(), os.O_BINARY)
    with socket.create_connection(('127.0.0.1', 1081), timeout=5) as target:
        target.settimeout(None)
        def send():
            try:
                while block := sys.stdin.buffer.read1(65536):
                    target.sendall(block)
                target.shutdown(socket.SHUT_WR)
            except OSError:
                pass
        threading.Thread(target=send, daemon=True).start()
        try:
            while block := target.recv(65536):
                sys.stdout.buffer.write(block)
                sys.stdout.buffer.flush()
        except (OSError, BrokenPipeError):
            pass


@contextlib.contextmanager
def loopback_relay(windows_python):
    executable = Path(windows_python).resolve(strict=True)
    if not executable.is_file() or executable.suffix.lower() != '.exe':
        raise RuntimeError('An explicit existing Windows Python executable is required')
    script = subprocess.check_output(['wslpath', '-w', str(Path(__file__).resolve())], text=True).strip()
    listener = socket.socket()
    listener.bind(('127.0.0.1', 1081))
    listener.listen(8)
    listener.settimeout(0.2)
    stop = threading.Event()
    slots = threading.BoundedSemaphore(8)
    threads, clients = [], set()
    lock = threading.Lock()
    def forward(client):
        process = None
        try:
            process = subprocess.Popen([str(executable), script, '--stdio'], stdin=subprocess.PIPE,
                                       stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
            def send():
                try:
                    while block := client.recv(65536):
                        remaining = memoryview(block)
                        while remaining:
                            written = process.stdin.write(remaining)
                            if not written:
                                raise BrokenPipeError('Proxy stdio child closed')
                            remaining = remaining[written:]
                    process.stdin.close()
                except (OSError, ValueError):
                    pass
            feeder = threading.Thread(target=send, daemon=True)
            feeder.start()
            while block := process.stdout.read(65536):
                client.sendall(block)
        except (OSError, ValueError):
            pass
        finally:
            with contextlib.suppress(OSError):
                client.shutdown(socket.SHUT_RDWR)
            client.close()
            if process is not None:
                if process.poll() is None:
                    process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
                for pipe in (process.stdin, process.stdout):
                    with contextlib.suppress(OSError):
                        pipe.close()
                feeder.join(timeout=2)
            with lock:
                clients.discard(client)
            slots.release()
    def accept():
        while not stop.is_set():
            try:
                client, _ = listener.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            if not slots.acquire(blocking=False):
                client.close()
                continue
            thread = threading.Thread(target=forward, args=(client,), daemon=True)
            with lock:
                clients.add(client)
                threads.append(thread)
            thread.start()
    owner = threading.Thread(target=accept, daemon=True)
    owner.start()
    try:
        yield
    finally:
        stop.set()
        listener.close()
        owner.join(timeout=2)
        with lock:
            remaining = list(clients)
        for client in remaining:
            with contextlib.suppress(OSError):
                client.shutdown(socket.SHUT_RDWR)
        for thread in threads:
            thread.join(timeout=7)
        if any(thread.is_alive() for thread in threads):
            raise RuntimeError('Owned proxy forwarding child did not retire')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stdio', action='store_true')
    parser.add_argument('--windows-python', type=Path)
    parser.add_argument('command', nargs=argparse.REMAINDER)
    args = parser.parse_args()
    if args.stdio:
        if sys.platform != 'win32':
            parser.error('--stdio is Windows-only')
        windows_stdio()
        return 0
    command = args.command[1:] if args.command[:1] == ['--'] else args.command
    if sys.platform == 'win32' or not args.windows_python or not command:
        parser.error('Run in WSL with --windows-python PATH -- COMMAND')
    with loopback_relay(args.windows_python):
        return subprocess.call(command)


if __name__ == '__main__':
    raise SystemExit(main())
