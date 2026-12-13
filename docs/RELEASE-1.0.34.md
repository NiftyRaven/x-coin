# X Coin 1.0.34

Lottery seat housekeeping.

## Seats

From block 149,624, a seat or a line entry whose handle has no accepted heartbeat for 600 seconds is left out of the next block. A new seat still needs a heartbeat in the last 180 seconds. A handle that was left out can check in again under the same admission rules.

When the seed is started with `-xbindpubkey`, a new handle from that height also needs a site HPF1 bind before the seed asks X. The flag takes two keys, separate from the claim-proof keys. `registeractivenode` accepts the bind hex. `relayphonehb` accepts a phone heartbeat. `source` on the lottery RPCs is `phone` or `desktop` for entries this node accepted. It is not written into the block.

Blocks before 149,624 are unchanged.

Package with `package-xcoin-1.0.34.yml`.
