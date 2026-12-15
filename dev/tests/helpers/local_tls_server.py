"""One-shot loopback TLS peer for the explicitly selected Windows diagnostic."""
import socket
import ssl
import sys

context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.load_cert_chain(sys.argv[1], sys.argv[2])
with socket.socket() as listener:
    listener.settimeout(15)
    listener.bind(('127.0.0.1', 0))
    listener.listen(1)
    print(listener.getsockname()[1], flush=True)
    connection, _ = listener.accept()
    with connection, context.wrap_socket(connection, server_side=True) as peer:
        peer.settimeout(15)
        if peer.recv(4) != b'ping':
            raise RuntimeError('Unexpected TLS payload')
        peer.sendall(b'pong')
