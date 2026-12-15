# TCP transport

`TcpServer` accepts sockets on the server executor and passes them to the app.
`TcpSession` is the framed connection used on both ends. It owns the socket,
stream decoder, and queued writes. Its socket executor serializes reads,
writes, timeouts, and the terminal close callback.

The app installs packet and close handlers before starting the connection.
Packet-handler exceptions close that connection. A deliberate refusal can
flush queued frames before closing. Reads time out while a partial frame is
pending. Writes have a deadline and a per-connection byte cap. An idle,
healthy connection is permitted to have no incoming frames.

`TcpClient` connects and starts its I/O worker from the owning thread. Sends
move frame bytes onto that worker. Callback users stop and join the worker
before destroying state that their handlers can access.

Packet categories, handshake state, and gameplay rules belong to the apps
and protocol module. The transport uses only the shared frame decoder and
opaque outgoing frame bytes.
