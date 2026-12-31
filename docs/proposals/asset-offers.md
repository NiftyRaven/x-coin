# Asset trade offers (level-1 DEX) and HTLC swap templates: Ravencoin and Evrmore

Status: draft 1, 2026-12-04. Core, RPC, wallet and tests in this branch; the Qt Trade page on top of the Qt asset pages.
Same bytes, same RPCs, same words on both chains. No consensus change, no fork, no new network service.
Wording: a P2AH address is a *token-controlled address*.

Sources and credit:
- BIP174 and the PSBT work of feat/psbt-p2ah (docs/proposals/psbt.md there); global proprietary subtype `01` was reserved
  there for this envelope.
- RIP-15 "User-Friendly Atomic Swap Process" (Ben Abraham, draft) and Raven Trader Pro (ben-abraham/raven-trader-pro,
  `777489c4`): the one-input, one-output `SINGLE|ANYONECANPAY` "signed partial". Our inner transaction has exactly that
  shape, so a Raven Trader Pro order can be decoded and taken (as a legacy order, without an envelope).
- Avian (MIT, AvianNetwork/avian-framework, docs/psbt-workflow-spec.md): listing, offer, expiry and indexer states as a
  checklist; the remark that the signature index must be known (here: always 0). No Avian code was copied.
- Evrmore DeFi roadmap, "Level 1 DEX" (Hans Schmidt, mastering_evrmore, the_evrmore_defi_roadmap and
  evrmore_support_for_2-step_on-chain_sighash_single_atomic_swaps): the two-step swap and the idea of an order book.
- EvrLight (Hans Schmidt, MIT, EvrmoreOrg/EvrLight, EvrLight_seller `seller.js` `generateHtlc`, whitepaper 2026-10-27,
  "Protocol details of EvrLight"): the asset HTLC on P2SH with bundled coins, the size-checked SHA-256 script. Template
  `evrlight` below is that script byte for byte.
- Sisyphus wallet (sisyphus-network/sisyphus-wallet, `htlc/script.go`, DESIGN.md sections 1.2, 11, 12): the selector-based
  SHA-256 HTLC used for every UTXO swap leg (template `sisyphus`), and the ten-step taker checklist for RIP-15 orders that
  `takeoffer` follows.

## 1. What an offer is

A maker signs one input and one output with `SIGHASH_SINGLE|SIGHASH_ANYONECANPAY` (`0x83`). The signature commits to that
input, to output 0, and to the transaction's version and lock time; nothing else. Anyone who has the offer can add inputs and
outputs of their own, sign them `ALL` and broadcast. The maker gets output 0; the taker gets whatever the maker's input held.

| Kind | Maker's input (spent whole) | Maker's output 0 | Taker adds |
|---|---|---|---|
| sell | one UTXO with exactly N units of asset A (no coins) | X coins to the maker | coin inputs, an output with A to the taker, coin change |
| buy | one UTXO with exactly X coins | N units of asset A to the maker | A inputs, A change, an output with the coins to the taker, coin inputs for the fee, coin change |
| swap | one UTXO with exactly N of asset A | M of asset B to the maker, no coins | B inputs, B change, A to the taker, coin inputs for the fee, coin change |

Coin for coin is refused (nothing to trade). The taker pays the whole fee of the trade. The maker pays only the setup and the
cancel transaction, if any.

### 1.1 Format (version 1)

An offer is a BIP174 version 0 PSBT. Text form: base64 (starts with `cHNidP8`). File form: the same text in a file, `.offer`.

Unsigned transaction:
- exactly one input and one output; any version (1 or 2); `nLockTime` = 0 (a later lock time would let the maker keep an
  option open until then, so it is refused);
- input 0: the offered UTXO, `nSequence` = `0xffffffff`;
- output 0: what the maker asks for, to an address of the maker.

Input 0 map:
- `PSBT_IN_NON_WITNESS_UTXO`: the whole previous transaction (required: legacy signature; the taker still uses its own
  UTXO set, see 1.4);
- `PSBT_IN_SIGHASH_TYPE`: may be absent (a finalized input drops it, and createoffer doesn't write it); if present it must be `0x83`;
- `PSBT_IN_SCRIPTSIG` (final): `<signature with hash type byte 0x83> <compressed public key>`, minimal pushes.
  The offered output must be a key hash (P2PKH), with or without one asset transfer. Other script types are refused in
  version 1 (P2SH multisig needs every signer to sign `0x83`, and the envelope signature in 1.2 needs one key).

Global map:
- `fc 06 'ASSETS' 00` = 32-byte genesis hash of the chain (feat/psbt), **required** in an offer;
- `fc 06 'ASSETS' 01` = the offer envelope (1.2), **required** for a version 1 offer.

Output 0 map: nothing required. The output may pay a key hash, a script hash (where assets on P2SH are allowed for an asset
output: Evrmore always, Ravencoin after assets_v2) or a token-controlled address.

No field repeats a name, an amount or an address: what is offered is the previous output, what is asked is output 0.

### 1.2 Envelope

Value of `fc0641535345545301`, 77 bytes:

| Offset | Size | Field | Rule |
|---|---|---|---|
| 0 | 1 | version | `01`. Another version is refused |
| 1 | 1 | flags | bit 0: has expiry; bit 1: ladder rung; bits 2-7 must be 0 (refused otherwise) |
| 2 | 4 | expiry height (LE) | 0 if bit 0 is clear; otherwise the first height at which the offer is no longer to be taken |
| 6 | 4 | created at height (LE) | the maker's tip when signing; information only |
| 10 | 1 | rung index | 0 unless bit 1; then 0 to count-1 |
| 11 | 1 | rung count | 1 unless bit 1; then 2 to 100 |
| 12 | 65 | envelope signature | recoverable compact signature (as `signmessage`) by the key of input 0 |

Envelope signature: over `SHA256d( ser_string("Asset offer envelope:\n") || genesis hash (32) || prevout txid (32) || prevout
index (4, LE) || envelope bytes 0-11 )`. The recovered key must be the key of the scriptSig. So the envelope can't be moved
to another offer, and nobody but the maker can change the expiry. The string differs from the `signmessage` prefix, so an
envelope signature is never a valid message signature and the other way round.

A ladder rung (bit 1) with index i spends output i of the setup transaction, so all rungs of a ladder share the prevout txid
and decodeoffer can check the index. Rungs are separate offers: each is signed at index 0 and is taken in a transaction of
its own.

Full key of the envelope: `fc0641535345545301` (9 bytes).

### 1.3 Chain binding

The chain field names the chain, and every RPC refuses an offer of another chain or without the field (decodeoffer shows it).
The signature itself binds the offer too: it commits to the prevout txid, which exists on one chain only (Evrmore's
airdrop paid Ravencoin addresses with new transactions, so no txid is shared). Test networks have their own genesis hashes.

### 1.4 What a taker checks (decodeoffer, takeoffer), in order

1. Form: a PSBT that reads (feat/psbt's strict reader), one input, one output, lock time 0, nothing after it, the chain
   field of this chain, an envelope of version 1 with known flags (or no envelope: a legacy RIP-15 order, see 1.6).
2. The scriptSig is exactly `<sig> <pubkey>`, minimal pushes, compressed key, strict DER, low S, hash type byte `0x83`.
3. The previous output comes from the node (UTXO set and mempool), not from the PSBT; it must exist and be unspent. The
   PSBT's copy must agree with it. Confirmations are counted (`minconf`, default 1, for takeoffer).
4. The script of the previous output is a key hash with or without one asset transfer, the key hash of the scriptSig's key.
   An input from a token-controlled address is refused (with P2AH in force every signature of such a transaction must be ALL).
5. The maker's signature verifies (the whole script, standard flags) over the offer at index 0.
6. The envelope signature verifies against the same key; the expiry height is above the next block's height.
7. Terms: asset names exist, amounts fit the asset's units, coin outputs are not dust, the offer is not coin for coin.
8. Policy: restricted assets (1.7), owner tokens (1.8), the wallet's own offer (refused by takeoffer).
9. takeoffer builds the transaction: the offer's input (scriptSig and sequence unchanged) and output 0 first, then the
   taker's output, then the taker's inputs, asset change and coin change (feat/psbt `FundPSBTTransaction`, which never
   picks an input from a token-controlled address). It checks again that input 0 and output 0 are the offer's, that every
   input verifies, and that the taker gets exactly what the previous output held.
10. Only then does it sign its own inputs `ALL` and broadcast. `dry_run` stops before signing and shows the preview.

### 1.5 Expiry and cancellation

A `SINGLE|ANYONECANPAY` signature can't expire. Consensus has no "not after", and no covenant is proposed. So:
- The expiry height is the maker's statement, signed (1.2). Takers refuse an expired offer. A taker who ignores it can still
  take the offer while the input is unspent: the only real cancellation is to **spend the input**.
- `canceloffer` spends the input back to a new address of the maker (fee from the wallet's coins, or from the input when it is
  a coin offer). The offer is then dead everywhere, whoever holds it.
- `listoffers` shows "expired" offers whose input is still unspent, so that the maker cancels them; `canceloffer` with
  `"expired"` cancels all of them in one transaction.
- Front-running a cancel: until the cancel confirms, a taker's transaction seen first wins. The maker gets the asked price
  in that case, which is what was offered.

### 1.6 Legacy orders (RIP-15, Raven Trader Pro)

decodeoffer and takeoffer also take the raw hex of a signed partial (one input, one output, `0x83`, lock time 0). It is
shown as `legacy: true`: no chain field (bound by its prevout only), no expiry (a free option until the input is spent), no
envelope. The same checks 2-10 apply. createoffer never writes that form.

### 1.7 Restricted assets

- Offering `$NAME`: the input's address must not be frozen and the asset must not be frozen globally (otherwise the input
  can't be spent; refused at create and take).
- Asking `$NAME`: the maker's address must pass the verifier and not be frozen, or output 0 would make the trade invalid
  (refused at create; checked again at take).
- Taking an offer of `$NAME`: the taker's receiving address must pass the verifier. A new address normally has no tags, so
  takeoffer asks for `address`. Change of a restricted asset goes to an address of its inputs that the verifier accepts
  (feat/psbt).
- Qualifiers (`#NAME`) and their tags: a qualifier is an asset like any other here. Tagging, freezing and verifier outputs are
  never part of an offer.

### 1.8 Owner tokens, unique assets, token-controlled addresses

- An owner token (`NAME!`) is the right to reissue, to make sub-assets and channels, and (assets_v2) to spend from every
  token-controlled address that names it. **Offering one is refused** unless `allow_owner_token` is true; the result then
  carries a warning. Asking for one is allowed, with a warning. takeoffer refuses to give away an owner token of the wallet
  unless `allow_owner_token`.
- Unique assets and message channel tokens are shown with their kind; a warning says that the unique token moves.
- The token-controlled-address warnings of feat/qt-assets-v2 (`TokenWarningTexts`) apply when an offered token controls a
  token-controlled address: decodeoffer lists them as `controls` (names of addresses known to this node's wallet).
- An offer from a token-controlled address is impossible (1.4.4). Output 0 may pay one.

### 1.9 Partial fills: ladders

A `SINGLE` signature fixes output 0, so one offer can't be filled in part. createoffer with `parts` = k (2-100) makes a
ladder: one setup transaction splits the offered amount into k equal outputs, and each is offered for 1/k of the ask (both
must divide exactly in the assets' units). Every rung is a full offer (flag bit 1, index, count). Takers take any rungs, one
transaction each. Cancelling one rung or all is spending their inputs.

### 1.10 Sharing offers

- **File** (`.offer`), **text** (copy/paste) and **QR** (the text, byte mode; a ladder is one QR per rung). The Qt page saves,
  loads, copies, pastes and shows the QR. Reading a QR from a camera or image is left to the phone or scanner (no decoder in
  the depends tree).
- **Relay channel (optional, off by default; not built in this branch).** Proposal for a later branch, so that the format
  doesn't have to change: a P2P message `offer` carrying the PSBT bytes, accepted only with `-offerrelay=1`, never advertised
  by a service bit unless on, at most 2,000 offers in memory, one per prevout, dropped when the prevout is spent or the
  expiry height passes, a per-peer rate limit, at most 4 KB each, legacy orders not relayed. The node exposes no new port.
  An on-chain bulletin (an `OP_RETURN` record that points to an offer, Hans's "chain as order book") would cost a fee per
  offer and adds nothing the file/text form doesn't; it stays a proposal (evrmore-planned C-8: on-chain offer fields need a
  new record letter, not bytes after `75`).
- Marketplaces and indexers can collect the text form; the taker's checks don't trust them (1.4.3).

### 1.11 Fees

- Maker: setup transaction (only when no UTXO holds exactly the amount), cancel transaction. Signing an offer is free.
- Taker: the whole fee of the trade, at the taker's fee rate, paid from the taker's coins. The maker's input carries no coins in
  a sell or swap offer; in a buy offer the maker's coins all go to the taker.
- No marketplace or protocol fee. Tolls (feat/tolls) are paid like in any transfer when that branch is merged; the taker's
  side grows by the toll (not handled in this branch: tolls are not on its base).

### 1.12 Abuse cases and defences

| Case | Defence |
|---|---|
| A fake offer: the advertised name, amount or price differ from the PSBT | Terms come from the node's UTXO set and output 0, shown by decodeoffer and the Trade page; nothing is read from a marketplace |
| An altered offer: input, output, version, lock time or envelope changed | The maker's signature or the envelope signature fails; refused |
| The `SIGHASH_SINGLE` bug (an input index without an output signs the constant 1) | Offers are one input, one output, index 0; the take puts them at index 0 and checks |
| Envelope stripped, to make an expired offer look open | It becomes a legacy order, shown with "no expiry" warnings. The maker's protection is to cancel (1.5) |
| Envelope moved to another offer | The envelope signature commits to the prevout and the chain |
| An offer of another chain or test network | Chain field and prevout; refused |
| The maker's input already spent, or spent while the taker builds | The node's UTXO set; the broadcast fails on a conflict; nothing is lost |
| Double take | The first transaction wins; the second is a mempool conflict |
| Maker cancels while a take is unconfirmed | First seen wins; takers wait for confirmations (`minconf` for the input, normal confirmations for the trade) |
| A setup transaction that is double-spent | Its rungs die; takers default to `minconf` = 1 on the offered input |
| Offer of an owner token (control of an asset or of token-controlled addresses) by mistake | Refused at create without `allow_owner_token`; warnings at take |
| Restricted asset output that can't be valid | Checked at create and take |
| An offer from a token-controlled address | Refused (consensus would refuse the take) |
| A lock time in the future (a delayed option) | Refused |
| Amount not allowed by the asset's units, dust outputs | Refused |
| Look-alike names (`GOLD` vs `GOLD/X`, `GOLD#1`) | Full name and kind shown; the Trade page shows the kind in words |
| Spam | Nothing is relayed by the node; the optional relay (1.10) is off by default and bounded |
| Front-running a public offer | Inherent; the maker gets the price asked whoever takes it |
| Free option: the maker's price can't move until cancelled | Expiry, a visible "expired" state and one-click cancel |
| Privacy: an offer links the input's address | createoffer's setup sends to a fresh address; output 0 is a fresh address |
| A large previous transaction makes the QR too big | A setup transaction is small; the Trade page says when a QR is too large |

## 2. HTLC templates

Hash time-locked contracts as P2SH redeem scripts. Coins and assets: an asset HTLC is the P2SH script followed by an asset
transfer (`c0 ... 75`), value 0 (Evrmore since 1.0; Ravencoin needs assets on P2SH, i.e. assets_v2 active). The HTLC address
can hold one coin output (bundled coins for the fees, as EvrLight does) and any number of asset outputs.

### 2.1 Template `evrlight` (default)

EvrLight's script, as in `seller.js` (`generateHtlc`):

```
OP_SIZE 0x20 OP_EQUALVERIFY OP_SHA256 <H: 32> OP_EQUAL
OP_IF   <recipient pubkey: 33>
OP_ELSE <locktime> OP_CHECKLOCKTIMEVERIFY OP_DROP <refund pubkey: 33>
OP_ENDIF OP_CHECKSIG
```
Bytes: `82 01 20 88 a8 20 <H> 87 63 21 <recipient> 67 <locktime push> b1 75 21 <refund> 68 ac`.
- Claim scriptSig: `<sig ALL> <secret: 32> <script>`.
- Refund scriptSig: `<sig ALL> <32 bytes that are not the secret> <script>`; we use 32 zero bytes (EvrLight uses random
  bytes; both work). `nLockTime` >= locktime, input sequence `0xfffffffe`.
- A hash equal to SHA256 of 32 zero bytes is refused (the refund's filler would then be the secret).

### 2.2 Template `sisyphus`

The Sisyphus wallet's script (htlc/script.go), as a P2SH redeem script (it is P2WSH on SegWit chains):

```
OP_IF   OP_SIZE 0x20 OP_EQUALVERIFY OP_SHA256 <H: 32> OP_EQUALVERIFY <recipient pubkey: 33>
OP_ELSE <locktime> OP_CHECKLOCKTIMEVERIFY OP_DROP <refund pubkey: 33>
OP_ENDIF OP_CHECKSIG
```
- Claim: `<sig ALL> <secret> OP_1 <script>`; refund: `<sig ALL> OP_0 <script>`, lock time as above.
- Selector malleability (any true value for OP_1) changes the txid of a claim but not its validity, as the wallet notes; our
  claim uses `OP_1`.

### 2.3 Common rules

- `H` = SHA-256 of a 32-byte secret (Lightning payment hashes are the same, so EvrLight's hold invoices fit).
- Locktime: a block height (< 500,000,000) or a Unix time (>= 500,000,000), minimally encoded (`CScriptNum`), 1 to 5 bytes.
  The Sisyphus wallet uses Unix times; EvrLight uses heights. The node takes both and says which.
- Public keys compressed; recipient and refund keys differ.
- decodehtlc accepts exactly these byte sequences (a script that runs the same but is encoded differently is "unknown").
- The secret: createhtlc makes it with the strong random generator when no hash is given, stores it in the wallet with the
  contract (wallet.dat, in the clear like the rest of the metadata; an encrypted wallet does not encrypt it) and returns it
  once. It must be kept until the claim confirms. The Qt wizard shows it after funding and can't be closed before the user
  confirms the backup. claimhtlc reads it from its argument, else from the wallet: the contract's own record, or the record
  of this wallet's contract with the same hash (the counter-HTLC of a swap); decodehtlc finds a revealed secret in a claim transaction that this
  node knows (wallet or mempool, or a txid with -txindex).
- Timeouts for a two-chain swap: the side that knows the secret (initiator) locks with the longer timeout (default
  2,880 blocks, about two days on both chains), the participant with half of it. Refunds can only be sent after the
  timeout; the wizard counts down the blocks. A refund transaction has nLockTime = the locktime (CHECKLOCKTIMEVERIFY needs at
  least that), so it can be mined only in the block after the locktime height (or once the median time has passed it);
  `refund_opens_in` and the refund errors count to that block.

### 2.4 Flows

Cross-chain or same-chain swap (Alice has GOLD on Evrmore, Bob coins on Ravencoin):
1. Alice: `createhtlc` on EVR with Bob's EVR pubkey as recipient, her refund key, no hash (secret made), locktime +2880,
   fund `{"asset":"GOLD","quantity":10,"coins":0.1}`. She sends Bob the contract (decodehtlc output or the script hex) and H.
2. Bob: `decodehtlc` on EVR with the funding txid checks amounts and timeout; `createhtlc` on RVN with Alice's RVN pubkey,
   his refund key, hash H, locktime +1440, fund 500 coins.
3. Alice: `claimhtlc` on RVN (reveals the secret).
4. Bob: `decodehtlc` on RVN with Alice's claim txid shows the secret; `claimhtlc` on EVR with it.
5. Timeouts: Bob `refundhtlc` after +1440 if Alice never claims; Alice after +2880.

EvrLight (asset for a Lightning payment): the seller funds an `evrlight` HTLC with the buyer's pubkey and the hold invoice's
payment hash; the buyer claims with the preimage; the seller settles the invoice with the preimage that the claim reveals,
or refunds after the timeout, which must come before the invoice expires.

## 3. RPCs (identical on both chains)

| RPC | What |
|---|---|
| `createoffer give want ( options )` | give/want: `{"asset":"NAME","quantity":n}` or `{"coins":x}`. Options: `expiry_blocks` (default 1440) or `expiry_height` (0 = none), `address` (maker's receiving address), `parts` (ladder), `utxo` `{"txid","vout"}`, `setup` (default true: may send a setup transaction), `allow_owner_token`, `conf_target`, `feeRate`. Result: `offers` (texts), `outpoints`, `setup_txid`, `warnings` |
| `decodeoffer "offer"` | Everything of 1.4 without the wallet's funding: `valid`, `errors`, `kind`, `give`, `want` (from the maker's view), `price`, `expiry_height`, `blocks_left`, `state` (open, expired, spent, unconfirmed), `confirmations`, `legacy`, `mine`, `warnings` |
| `takeoffer "offer" ( options )` | Options: `address`, `minconf` (1), `conf_target`, `feeRate`, `allow_owner_token`, `dry_run`. Result: `txid` (or the preview), `fee`, `you_give`, `you_receive`, `warnings` |
| `canceloffer "offer_or_outpoint" ( options )` | Spends the input to a new address; `"expired"` cancels all expired ones. Result: `txid`, `cancelled` |
| `listoffers ( include_closed )` | The wallet's offers: `outpoint`, `state` (open, expired, taken, cancelled, spent), `give`, `want`, `expiry_height`, `offer`, `spent_by` |
| `createhtlc options` | `recipient_pubkey`, `refund_pubkey` (default: new wallet key), `hash` (default: new secret), `locktime` or `blocks` (default 2880), `template`, `fund` `{"coins":x}` or `{"asset","quantity","coins"}`. Result: `script`, `address`, `hash`, `secret` (new only), `locktime`, `txid` |
| `claimhtlc "contract" ( "secret" outpoints options )` | Contract: script hex or the HTLC address of a stored contract. Outpoints: array of `{"txid","vout"}` or a txid (all its outputs to the contract). Options: `address`, `feeRate`, `conf_target` |
| `refundhtlc "contract" ( outpoints options )` | After the locktime |
| `decodehtlc "contract" ( "txid" )` | Contract: script hex, a stored HTLC address, or the txid of a claim or refund; txid: the funding transaction.  Template, hash, keys and their addresses, locktime and its kind, P2SH address, which keys are this wallet's, outputs found, state, revealed secret |

## 4. Decisions (proposed; owner may change)

- O-1 Version 1 accepts only key-hash inputs. Multisig/P2SH offers later, with a version 2 envelope signed differently.
- O-2 Every rung is signed at index 0, so one rung per transaction. Several rungs per transaction (rung i at index i) would
  need the taker to fill indices before it with its own outputs; not worth it yet.
- O-3 The envelope is required for created offers; legacy orders are taken with warnings.
- O-4 Default expiry 1440 blocks (about a day; both chains have one-minute blocks). Default `minconf` 1 for takers.
- O-5 No relay in this branch (1.10 is the proposal). The owner decides whether a later branch adds it.
- O-6 HTLC default template `evrlight` (Hans's), `sisyphus` for the Sisyphus wallet. Both decoded.
- O-7 Secrets stored in wallet.dat unencrypted, like labels; the wizard insists on a backup. Encrypting them with the wallet
  key would need a wallet format change.
- O-8 Offered outputs are locked in the wallet (re-locked when it loads). `listmyassets` and the balances that leave out
  locked coins don't show them until the offer is taken or cancelled; `listoffers` does.
- O-9 Qt QR codes are shown (qrencode), not read: no camera or image decoder is built in. Paste the text instead.
