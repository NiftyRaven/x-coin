# Partially signed transactions (PSBT) with assets

The same text, format and RPCs on Ravencoin and Evrmore. No consensus change, no fork.

Based on [BIP174](https://github.com/bitcoin/bips/blob/master/bip-0174.mediawiki) version 0.

## Credit

- `src/psbt.{h,cpp}` and the BIP174 vectors are from Bitcoin Core 0.19.1 (MIT): Andrew Chow's #13557, #13723, #13932 and
  #14588, with later changes by Pieter Wuille, Glenn Willen and others. The commit that imports them has Andrew Chow as author.
  The second commit adapts them to the signing code of this base (0.15), which has no `SigningProvider`.
- Ideas from Avian (MIT, AvianNetwork/Avian, Craig Donnachie): asset outputs in `walletcreatefundedpsbt` (`bf6b6a844`), refusing
  SINGLE without an output (`c454adb5d`), and telling a signer what each asset output does (`8ee72dfd6`). Their code sits on
  Bitcoin Core 30 with `SIGHASH_FORKID`, so none of it was copied.
- Requests: Ravencoin #738 (BIP174), #862 (hardware wallets).

## Format

### What standard fields carry

| Thing | Where |
|---|---|
| Asset of an output | its `scriptPubKey`, in the unsigned transaction |
| Asset of an input | `scriptPubKey` of the spent output, in `PSBT_IN_NON_WITNESS_UTXO` |
| Issue, reissue, tag, freeze, verifier, message | outputs of the unsigned transaction |
| Multisig | `PSBT_IN_REDEEMSCRIPT`, `PSBT_IN_WITNESSSCRIPT` |
| Hardware wallet paths | `PSBT_IN_BIP32_DERIVATION`, `PSBT_OUT_BIP32_DERIVATION`, `PSBT_GLOBAL_XPUB` |
| Hash type an input is to be signed with | `PSBT_IN_SIGHASH_TYPE` |
| Preimage of a P2AH output that is spent | `PSBT_IN_HASH160` (`0x0c`) |

So no field repeats a name or amount. A second copy could contradict the script, and signers would have to choose.

### Proprietary fields

Type `0xFC`, identifier `ASSETS` (6 bytes), shared by both chains:

```
key   = FC 06 41 53 53 45 54 53 <subtype: compact size> <key data>
```

| Map | Subtype | Key data | Value | Meaning |
|---|---|---|---|---|
| global | `00` | none | 32 bytes | Hash of the genesis block of the chain, in the byte order of a block header |
| output | `00` | none | 4 to 482 bytes | P2AH preimage whose HASH160 is in this output (feat/p2ah) |

All other subtypes are reserved. Unknown ones are kept, as BIP174 says. `01` in the global map is meant for the envelope of a
swap offer.

Full key of the chain field: `fc0641535345545300`.

**Chain field.** The two chains have the same transaction format, the same key formats and partly the same owners. The field
stops a wallet from working on a PSBT of the other chain, or of a test network. A wrong value is refused by every RPC except
`decodepsbt`, which shows it. A missing field is fine (standard tools don't write it) and gives a warning.

### Reading

Refused: a second record with the same key in a map, a key of the wrong size, trailing bytes in a value or after the PSBT,
version above 0, a partial signature that is not 9 to 73 bytes, public keys that are not on the curve, a HASH160 preimage with
another hash, a non-witness UTXO with another txid or without that output, a witness UTXO that differs from the non-witness UTXO,
an amount out of range in a witness UTXO.

Accepted, as in newer versions of BIP174 and Bitcoin Core: both kinds of UTXO in one input, and a witness script next to a
non-witness UTXO. Bitcoin Core 0.19.1 refused those.

## What standard tools see

| Tool does | Result |
|---|---|
| Decode, keep, combine (Bitcoin Core `combinepsbt`, HWI, libraries) | Works. The proprietary fields are kept |
| Show an asset output | "nonstandard" script with value 0. No name, no amount |
| Sign a coin input on P2PKH or P2SH multisig | Works, if the tool allows the chain's addresses and key paths |
| Sign an asset input on P2PKH | Only if the tool takes the whole `scriptPubKey` as script code. The signature is ECDSA over the usual legacy hash, whose script code is the output script **including** `c0` and the asset data |
| Sign an asset input on P2SH | The script code is the redeem script as usual. A tool that looks for 23 byte P2SH scripts does not recognise it |
| Finalize an asset input | Key hash: `<signature> <public key>`, P2SH: as usual. Tools that check the script type refuse; `finalizepsbt` here does it |

A hardware wallet has to learn the asset script before it can show what it signs. Until then it must refuse or warn. An output
with value 0 whose script isn't shown is not a safe thing to approve.

## Signing rules

1. **Hash type ALL unless the caller says otherwise.** `PSBT_IN_SIGHASH_TYPE` alone does not make a wallet use another type. If
   it names one, the caller has to name the same one. ALL is not written to the field.
2. **SINGLE needs an output at the same index**, for signing and for accepting a signature. Without it a legacy signature covers
   the constant 1.
3. **A legacy input needs the previous transaction.** So does an input whose output has an asset or no coins: no signature of a
   witness commits to asset data.
4. **Signatures are checked when they are read** (`walletprocesspsbt`, `combinepsbt`, `finalizepsbt`, `walletcreatefundedpsbt`
   with a PSBT to start from): a partial signature or final script that does not fit the transaction is refused. `decodepsbt` and
   `analyzepsbt` show it.
5. **Contradicting PSBTs are not combined**: different transactions, chains, scripts, UTXOs or hash types.
6. **A wallet compares claims with its own transactions.**
7. Finalizing removes everything but the UTXO and unknown fields. A final scriptSig is only built if it verifies.

Nothing here can stop a signer who signs without reading. `decodepsbt` is there to be read first.

## RPCs

Same names and arguments as Bitcoin Core where the function is the same.

| RPC | Role | Differences |
|---|---|---|
| `createpsbt inputs outputs (locktime)` | Creator | Outputs of `createrawtransaction`, so all asset operations. In an array the order is kept and an address may be there more than once. `sighashtype` per input |
| `converttopsbt hex (permitsigdata)` | Creator | |
| `walletcreatefundedpsbt inputs outputs (locktime options bip32derivs)` | Creator, Updater | Adds assets, owner tokens and qualifiers as well as coins; asset change; inputs of others; `options.psbt` to start from an offer |
| `utxoupdatepsbt psbt (keys scripts)` | Updater | Adds whole transactions (from the mempool, the chain or `-txindex`), keys with their origin and scripts; needs no wallet |
| `walletprocesspsbt psbt (sign sighashtype bip32derivs finalize)` | Updater, Signer, Finalizer | `signed` and `warnings` in the result |
| `combinepsbt txs` | Combiner | Refuses contradictions and bad signatures |
| `joinpsbts txs` | Creator | Keeps the order, and the signatures that stay valid |
| `finalizepsbt psbt (extract)` | Finalizer, Extractor | |
| `decodepsbt psbt` | | `summary`, `chain`, `state` of each input, `signatures_valid` |
| `analyzepsbt psbt` | | `rules`: the transaction against the asset rules of the chain, before anybody signs |

`bip32derivs` defaults to true.

### Summary

`decodepsbt` → `summary`:

- `coins`: in, out, burned, fee;
- `assets`, `owner_tokens`: name, type, in, out, issued, the addresses they come from, the outputs they go to;
- `restricted_assets`: names that are moved, issued, frozen or reissued;
- `outputs`: what each output does (`coin`, `transfer`, `issue`, `issue owner token`, `reissue`, `tag address`,
  `untag address`, `freeze address`, `unfreeze address`, `freeze asset`, `unfreeze asset`, `verifier`, `data`, `script`);
- `change`: outputs that look like change, each with the reason: `wallet` (this wallet says so), `address of an input`, or
  `claimed by the derivation path` (only whoever made the PSBT says so);
- `wallet`: what this wallet gains or loses;
- `warnings`: inputs that are spent, unknown or only claimed; another chain or none; hash types other than ALL with what they
  leave open; every owner token that a signature spends, and whether it is this wallet's; assets that don't balance; owner tokens and unique assets that move to another address; a verifier that is set;
  a freeze of everything; a fee below zero or above `-maxtxfee`.

The fee and the amounts are only as good as the UTXOs: `analyzepsbt` and the warnings say when one is missing.

### Funding

- Outputs that transfer an asset are paid from the inputs that are given and then from the wallet. Operations that need an owner
  token or a qualifier have an output for it in `createrawtransaction`, so it is added as an input.
- What is left of an asset goes to `assetChangeAddress`, else to the coin change address. Change of a restricted asset goes to an
  address of its inputs if the verifier refuses that one or it is frozen.
- **Inputs of others are used in full.** If a given input has more of an asset than the outputs take, the rest is change of whoever
  funds. The owner sees it in `summary.wallet` and must not sign.
- Outputs of the caller keep their positions, except in an issue or reissue, where the last outputs have to stay last.
- The burn is an output that the caller gives, as in `createrawtransaction`.
- Sizes of inputs of others are estimated (108 bytes for a key hash, 300 for a script hash that isn't known).
- Watch-only coins and assets: `includeWatching`. Assets at a watched address are found if the wallet can tell the size of the input
  (`importpubkey`, or `importaddress` with the redeem script); otherwise the input has to be given. `listmyassets` shows them with
  `include_watchonly`.

### Derivation paths

A wallet writes the fingerprint of its master key and the path (`m/44'/175'/0'/0/n`, or `m/0'/0'/n'` without BIP44) for its own keys
in inputs and outputs. They are checked against the seed, so keys of another seed have none. While a wallet is locked the
fingerprint is known only if it was unlocked since the start.

For keys that are in no wallet: `utxoupdatepsbt psbt '["[d34db33f/44'"'"'/175'"'"'/0'"'"']xpub.../0/*"]'`.

## Flows

### Two wallets, one transaction

```
alice$ walletcreatefundedpsbt '[{"txid":"<bob asset>","vout":1}]' '[{"<alice>":{"transfer":{"GOLD":10}}},{"<bob>":25}]'
bob$   decodepsbt PSBT            # wallet: coins +25, GOLD -10; warnings
bob$   walletprocesspsbt PSBT
alice$ walletprocesspsbt PSBT_BOB
alice$ finalizepsbt PSBT_BOTH
alice$ sendrawtransaction HEX
```
In any order, or at the same time and then `combinepsbt`.

### Multisig custody of an asset or owner token

Needs assets on P2SH: in force on Evrmore, `assets_v2` on Ravencoin. Coins on P2SH work on both today.

1. Every holder: `addmultisigaddress 2 '["pub1","pub2","pub3"]'`. The coordinator: `importaddress <redeem script> "" false true`.
2. Deposit: `transfer "VAULT!" 1 <address>`.
3. The coordinator or a holder builds the transaction. The custody input is given, so that nothing depends on which wallet watches:
   ```
   walletcreatefundedpsbt '[{"txid":"...","vout":2}]' \
     '[{"n1ReissueAsset...":100},{"<dest>":{"reissue":{"asset_name":"VAULT","asset_quantity":5,"owner_change_address":"<custody>"}}}]'
   ```
   or `createpsbt` and `utxoupdatepsbt PSBT '["[f1/48'"'"'/175'"'"'/0'"'"']xpub1/0/7", ...]' '["<redeem script>"]'` without a wallet.
4. `analyzepsbt`: are the rules met, who is next.
5. Each holder: `decodepsbt`, then `walletprocesspsbt`. Each sees the owner token in and out, and where it goes.
6. `combinepsbt`, `finalizepsbt`, `sendrawtransaction`.

The address of the owner token change is the thing to check. If it isn't an address of the inputs there is a warning.

### Swap offer

```
maker$ createpsbt '[{"txid":"<asset>","vout":0,"sighashtype":"SINGLE|ANYONECANPAY"}]' '[{"<maker>":25}]'
maker$ walletprocesspsbt PSBT true "SINGLE|ANYONECANPAY"        # the offer
taker$ decodepsbt OFFER
taker$ walletcreatefundedpsbt '[]' '[{"<taker>":{"transfer":{"GOLD":10}}}]' 0 '{"psbt":"OFFER"}'
taker$ walletprocesspsbt PSBT
```
The signature covers the input and the output at index 0, the version and the lock time. Everything else is the taker's. The offer is
open until its input is spent: the maker cancels by spending it. Several offers in one transaction need an offer each at its own
index, so the first PSBT of `joinpsbts` keeps its signatures and the others have to be made for their index.

Do not offer an owner token this way without a thought for what it controls. With P2AH active the consensus rule "every signature is
ALL" protects the vault, not the token.

### P2AH vaults with several holders

In the commit on top of feat/p2ah (branch feat/psbt-p2ah):

- A vault input has no signature. Its preimage is in `PSBT_IN_HASH160`, and the wallet that knows it adds it. `finalizepsbt` turns it
  into the scriptSig.
- `createassetauthtx` and `walletcreatefundedpsbt` with vault inputs and the key tokens as inputs; each token holder signs the token.
- **Consent.** Signing for a token that a vault input names is the authority to spend the vault. `walletprocesspsbt` refuses and lists
  what would be spent, unless `allow_assetauth` is true. An input whose transaction isn't in the PSBT, or a vault without its preimage,
  counts as "may be authorised". The consent is an argument of the call. It is never in the PSBT, where somebody else could have put it.
- Every signature in such a transaction is ALL: other types are refused.
- `decodepsbt` → `summary.vaults`: each vault input with its names and threshold, the tokens in the transaction, and whether it is
  authorised.
- Output subtype `00` carries the preimage of a vault that receives, so that the next holder can see which names control the change.

## Tests

- `src/test/psbt_tests.cpp`: fields, key paths, key expressions, hash types, claimed outputs, P2SH/P2WSH/nested multisig in every order,
  altered PSBTs, about 14000 malformed ones.
- `test/functional/rpc_psbt.py`: BIP174 vectors; coins; multisig with a watch-only coordinator; two and three signers with assets; owner
  tokens; restricted assets; swaps; key paths; assets on P2SH where the chain has them; replayed and altered PSBTs; 450 mutated PSBTs
  through seven RPCs; a locked wallet.

## Checked with another implementation

`~/notes/rvn/tools/psbt_embit_check.py` (embit 0.8.0 from PyPI, sha256 pinned) against regtest nodes of both chains:

- It reads our PSBTs and writes them to the same bytes, keeps the chain field as an unknown field, reads the paths, fee, UTXOs and
  redeem scripts. Its combine and ours give the same PSBT.
- It signs coin inputs on a key hash and in 2-of-2 P2SH, with a key and with a seed and paths (as a hardware wallet would), and the
  node finalizes and broadcasts.
- **Assets on a key hash**: it sees a 45 byte script it doesn't know with value 0, can't show an address for an asset output, and
  still signs, because its legacy hash uses the whole scriptPubKey as script code. The node accepts that signature. A signature over
  only the first 25 bytes is refused as altered.
- **Assets on P2SH** (Evrmore): it signs with the redeem script; accepted.
- An offer: it does not use SINGLE|ANYONECANPAY because the PSBT asks for it, only when told; the node takes such an offer.

No hardware wallet was tried.

## Not here

GUI, hardware wallet drivers, output descriptors, PSBT version 2, file import and export, the offer envelope and its relay, tolls.

## Decided

- The identifier stays `ASSETS`.
- A PSBT without a chain field gives a warning and is not refused.
- Signing for an owner token needs no consent of its own when no vault is spent. Each such signature is a warning line in
  `decodepsbt` and in the result of `walletprocesspsbt`.
- Wallets track assets of watch-only addresses. Existing results stay as they are: `listmyassets` has `include_watchonly`, funding has
  `includeWatching`.
