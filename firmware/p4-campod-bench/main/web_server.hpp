// A read-only HTTP server on the board's Ethernet port, so a recording can be pulled at the bench without
// taking the card out: README.md, "Pulling a capture over Ethernet".
#pragma once

class Recorder;

void web_server_start(const Recorder &recorder);  // while it records, nothing is read from the card
