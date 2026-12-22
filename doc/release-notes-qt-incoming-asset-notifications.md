Qt: notifications of received assets
------------------------------------

A received asset has a notification of its own: "Incoming asset: NAME", with the asset on a line of its own
(sent ones say "Sent asset: NAME"). Before, the notification of an asset looked like one of XFER. Assets hidden in
the asset list are not announced when they come in, since they are mostly
sent unasked; what the wallet sends is still announced.

No RPC change. Electrum and ElectrumX need no counterpart.
