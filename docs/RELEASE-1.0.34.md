# X Coin 1.0.34

Lottery seat housekeeping. This is a consensus change at block 149,624.

## Seats

Every node must update to 1.0.34 before block 149,624. From that block each seat and waiting-line entry records the height it was last heard. Heard at this height is the seed's word. The seed is the only block producer. That height moves forward when a heartbeat for the same id and handle has arrived. A check-in counts from when it arrives if it was signed within the last 180 s, so a clock more than 180 s slow loses its seat. The entry can be left out when the block time is at least 600 seconds after the block that recorded the height. The producer does not leave entries out while it is catching up, or in the first 180 seconds after the process starts. Other removals stay the 60-block unverified replacement and promotion. Older nodes stop syncing at block 149,624 until they are updated. The master seed is the only block producer, so there is no second chain. Testnet activation moved to 5,000,000.

A handle that was left out can check in again under the same admission rules. A 1.0.34 start clears rejected-block marks from that height up when it clears at least one rejected block, and then unbans the seed, so a wallet that already stopped on one of those blocks tries them again. It does this once.

## Binds

When `-xclaimproofpubkey` is set, a new handle from block 149,624 needs an HPF1 bind signed by those keys before the seed asks X. A stored bind is fetched again once its expiry is within 10 minutes, and at most once every 5 minutes. A failed fetch waits 5 minutes. The digest tag is `xcoin-hpf-v1`. A claim signature does not verify as a bind. Keys are read at startup. A handle that is already seated or waiting stays on later heartbeats from the same payout script without a new bind. `registeractivenode` takes an optional bind hex. `relayphonehb` accepts a phone heartbeat and is refused when no claim-proof pubkey is set. `source` on the lottery RPCs is `phone` or `desktop` for entries this node accepted. It is not written into the block.

Package with `package-xcoin-1.0.34.yml`.
