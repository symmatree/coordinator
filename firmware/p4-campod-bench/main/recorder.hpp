// Records what the pod is told to, as soon as it can, and says what it is waiting for when it can't.
#pragma once

#include "recording.hpp"

class Recorder {
   public:
    explicit Recorder(Parts parts) : p_(parts) {}
    [[noreturn]] void run();
    Counts &counts() { return counts_; }

   private:
    void try_to_record(const std::string &stream_id);

    Parts p_;
    Counts counts_;
};
