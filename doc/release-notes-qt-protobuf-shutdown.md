Qt: protobuf is shut down once, when the program leaves
-------------------------------------------------------

The payment-request server shut the protobuf library down in its destructor. With protobuf 2.6 (the version the
release builds use from depends) that freed the default values of the payment-request messages, so a second
payment-request server in the same process read payment requests with freed memory (`std::bad_alloc`). The GUI
makes only one, but the Qt test binary makes several and aborted in PaymentServerTests. The library is now shut
down by an exit handler. No change for users of the GUI.
