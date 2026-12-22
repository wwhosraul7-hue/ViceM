@echo off
rem Starts this VI:MP server with server\server.cfg. The port is in that file (endpoint_add_udp and
rem endpoint_add_tcp, 7788): allow it when Windows asks, and open it for UDP and TCP. Ctrl+C stops the server.
rem Extra flags go to vimp-server, for example: start.bat --name "My server"
cd /d "%~dp0"
vimp-server.exe --cfg server\server.cfg %*
pause
