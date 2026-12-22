#!/bin/sh
# Starts this VI:MP server with server/server.cfg. The port is in that file (endpoint_add_udp and
# endpoint_add_tcp, 7788): open it for UDP and TCP. Ctrl+C stops the server. Extra flags go to vimp-server,
# for example: ./start.sh --name "My server"
cd "$(dirname "$0")" || exit 1
exec ./vimp-server --cfg server/server.cfg "$@"
