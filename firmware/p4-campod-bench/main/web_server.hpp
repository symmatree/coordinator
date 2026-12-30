// A read-only HTTP server on the board's Ethernet port, so a recording can be pulled at the bench without
// taking the card out: README.md, "Pulling a capture over Ethernet".
#pragma once

void web_server_start();
