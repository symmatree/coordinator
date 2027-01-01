# pod-model

[docs/pod-model.md](../../docs/pod-model.md) as C++20: what a camera pod can be told, what it says, and its log, for any pod
and any channel. No ESP-IDF, no Linux and no camera library in it. The ESP32-P4's firmware
([firmware/p4-campod-bench](../../firmware/p4-campod-bench)) is built with it.

| File | What |
|------|------|
| `pod.{hpp,cpp}` | `pod::Pod`: what is wanted, the settings, and the rules for what is allowed when. `pod::Device` is what a pod's own hardware has to supply. `pod::Status`, and its fields by name for the log and JSON |
| `log_buffer.{hpp,cpp}` | `pod::LogBuffer`: lines waiting for the recording, and which of them go on a bus as well |
| `can_node.{hpp,cpp}` | `pod::CanNode`: the model over DroneCAN, on libcanard's C++ API |
| `dsdl/campod` | our two messages: `Record` to the pods, `PodStatus` from them |
| `test_*` | on the host; the P4's image build runs them. `test_can_node.py` has pydronecan at the other end |

A channel calls `Pod` from its own task. `Pod` and `LogBuffer` take calls from any.
