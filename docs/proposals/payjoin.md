# PayJoin (BIP 78) for Ravencoin

Status: implemented on feat/payjoin (wallet RPC + loopback endpoint), regtest-tested. Identical on Evrmore (scheme
`evrmore:`). Protocol: BIP 78 version 1, unchanged on the wire.

## What it is
The receiver adds one of its own coins to a payment and takes it back in its payment output. The transaction looks
like an ordinary payment with change, but its inputs belong to two people and the payment amount is hidden. Either side
can always fall back to the plain payment (the "original"), which is fully signed before anything is sent.

## Chain adaptations
- No segwit in use: size = vsize. Fee rates on the wire are satoshis per byte; RPCs use RVN per kB.
- Coin inputs on both sides are exactly pay-to-pubkey-hash. A sender with other inputs gets `unavailable`.
- An added input is counted as 148 bytes (`PAYJOIN_INPUT_SIZE`) in the fee rules.
- Coins only: every input spent and every output of the original and of the proposal must be exactly the P2PKH or the
  P2SH template. That refuses every asset form (transfer, issue, reissue, owner, qualifier, restricted, tags and
  freezes, P2SH assets, token-controlled addresses), OP_RETURN, post-quantum outputs and any later output form. The
  receiver never adds an asset coin.

## Receiver
`-payjoinport=<port>` opens a second HTTP listener on 127.0.0.1 and ::1 only. It serves nothing but
`POST /pj/<session>` (the RPC is not reachable through it) and accepts loopback peers only: a reverse proxy, a Tor
onion service or Sisyphus run by the user forwards to it, and `-payjoinurl=<base>` names that public face in URIs.
Setting the port turns on `-server`. `payjoinreceive ( amount "label" options )` makes a new address and session and
returns the URI (`raven:<address>?amount=..&pj=..&pjos=0`).

Checks on the original, in order: version 1 (`version-unsupported`, with `"supported": [1]`); open session
(`unavailable`); a PSBT whose inputs are all finalized and carry their UTXO; coin scripts only; sender inputs P2PKH with
one sequence (`unavailable` otherwise); exactly one output to the session's address, at least its amount; no input of
the receiver's wallet; no input seen before (this run, or spent in the mempool); the transaction passes the mempool
test. Failures answer HTTP 400 with `{"errorCode", "message"}` (the well-known text only).

The proposal: sender inputs and outputs keep their order; one receiver coin (confirmed, P2PKH, not locked, chosen to
avoid the "unnecessary input" look where possible) is inserted at a random position with the sender's sequence; its
value is added to the payment output. The fee keeps the original's rate (and `minfeerate`); the sender's allowed
contribution (`additionalfeeoutputindex`, `maxadditionalfeecontribution`) is used first but never above the added
input's cost at the original rate and never below dust; the rest comes out of the receiver's increase
(`not-enough-money` if the coin can't pay its share). The receiver never substitutes or adds outputs. Sender inputs and
all outputs carry nothing but the transaction; the receiver's input carries its previous transaction and final
scriptSig. The coin stays locked; after `-payjoinfallback` seconds (default 60) the receiver broadcasts the original if
neither transaction appeared.

## Sender
`payjoinsend "uri" ( options )` builds and signs the original (fee output = change), POSTs it with
`v=1&additionalfeeoutputindex=..&maxadditionalfeecontribution=..&minfeerate=..&disableoutputsubstitution=true`, checks
the proposal, signs and broadcasts. On any failure it broadcasts the original (unless `fallback=false`). The node
reaches loopback endpoints only (no TLS client); HTTPS senders are Electrum and Sisyphus. Output substitution is
disabled unless `allow_output_substitution` and the URI allow it.

Sender checks (ids, in the order they are applied; shared with Electrum and sisyphus-wallet through
src/test/data/payjoin_vectors.json):
`bad-psbt`, `version-changed`, `locktime-changed`, `missing-sender-input` (no inputs), then per input:
`mixed-sequence`, `input-keypaths`, `input-partial-sigs`, for sender inputs `sender-sequence-changed`,
`sender-input-finalized`, `sender-input-utxo`, for receiver inputs `missing-sender-input` (reordered/repeated),
`receiver-input-not-final`, `receiver-input-no-utxo`, `asset-script`, `receiver-input-type`; then
`missing-sender-input`, `no-receiver-input`, `too-many-inputs` (more than 10); per output `output-keypaths`,
`asset-script`, `payment-substituted` (payment decreased), `output-decreased`; then `payment-substituted` (payment
output missing with substitution disabled) or `missing-sender-output`; then `fee-decreased`,
`fee-contribution-too-high`, `fee-contribution-not-fee`, `fee-contribution-over-input-cost`, `fee-rate-below-min`
(on the size with the sender's signatures back in; checked again after signing).

## RPCs
| RPC | Side | What |
|---|---|---|
| payjoinsend "uri" (options) | sender | everything, with fallback |
| payjoincreateoriginal "uri" (options) | sender | the signed original, endpoint and query, for other transports |
| payjoinsignproposal "original" "proposal" "address" "query" | sender | checks + signs; returns the transaction |
| payjoinreceive (amount "label" options) | receiver | session + URI |
| payjoinprocessoriginal "original" "address" ("query" amount) | receiver | checks + adds and signs a coin, for endpoints outside the node |

## RBF
The receiver copies the sender's sequence, so a signalling original gives a signalling PayJoin. `bumpfee` refuses a
PayJoin (inputs that are not the wallet's); use CPFP.

## Privacy limits
Two parties only; the receiver learns the sender's coins of this payment and the sender one receiver coin. Probing
costs a real, broadcastable payment per coin learnt. The endpoint request shows the sender's IP to the receiver
unless a proxy or Tor is used. Asset transactions get nothing from PayJoin.

## Tests
src/test/payjoin_tests.cpp (vectors; the receiver rebuilds the vectors' proposal byte for byte),
test/functional/wallet_payjoin.py (two wallets on regtest, loopback endpoint), vectors written by
contrib/payjoin/gen_payjoin_vectors.py.
