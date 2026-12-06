# Wallet UI and coin-selection audit

Audited at master `2167781` (X Coin 1.0.29) before the fixes in this branch. Consensus, validation, chain parameters, lottery production, and peer-to-peer rules were not changed. Line numbers below are from that tree.

## How legacy mode is selected

Legacy is the light theme, not a second product.

- Settings → Display → **Enable Dark Mode** (`src/qt/forms/optionsdialog.ui` darkModeCheckBox, default checked).
- The flag is `fDarkModeEnabled` in `src/qt/optionsmodel.cpp` (loaded around line 110). When the key is missing it is stored as true, so a new install opens in the dark X theme.
- `src/qt/raven.cpp` around line 753 applies `DarkStyle` only when that flag is true. When it is false the application uses the desktop Qt style. That is the light layout people keep asking for.
- **Balances (legacy)** is a separate page, not the theme. `src/qt/ravengui.cpp` registers it (`gotoBalancesPage`, around lines 630 and 738). `src/qt/walletview.cpp` `gotoBalancesPage` shows the original overview (`OverviewPage`) inside a scroll area. Home / Send / Receive are the newer X pages.

Turning dark mode off does not redraw the running window. `optionsmodel.cpp` saved the flag and did not mark a restart, so the checkbox looked broken until the wallet was started again.

## Coin selection

### Dust and small UTXOs are left behind

`CWallet::SelectCoinsMinConf` (`src/wallet/wallet.cpp` around line 2753) only puts a coin into the knapsack when its value is below `target + MIN_CHANGE`. `MIN_CHANGE` is one cent (`src/wallet/wallet.h` line 61). Anything larger is kept only as a single “lowest larger” coin. When a bigger coin is close to the target, the small outputs are not chosen. That is why a normal send will not gather dust, and why consolidation never happens by itself.

`AvailableCoinsAll` (`src/wallet/wallet.cpp` around line 2323) accepts `nMinimumAmount` and `nMaximumAmount` and never reads them. `listunspent`’s `minimumAmount` / `maximumAmount` therefore did nothing. The default minimum on the C++ signature is 1 satoshi (`wallet.h` around line 845), which also had no effect.

### A checked coin is not always what gets spent

Two separate gaps:

1. **Tree mode does not record the check.** `CoinControlDialog::viewItemChanged` (`src/qt/coincontroldialog.cpp` around line 378) only calls `Select` when the row’s hidden txid is 64 characters. In tree mode the address row has no txid. `Qt::ItemIsTristate` does not check the children. `buttonSelectAllClicked` (around line 182) only sets the top-level checkbox, which in tree mode is that address row. Select all, and “select this address”, could leave `HasSelected()` false. The send then fell through to the knapsack above, which skips dust. The coins the person thought they had picked were not the coins that were spent.

2. **Asset outputs are dropped with no error.** `AvailableCoinsAll` (around line 2482) skips every asset script while it is collecting XFER. `SelectCoins` (around line 2827) then spends whatever survived that filter. A selected asset output disappears. If the remaining XFER still covers the amount, the transaction is built from a different set than the one on screen. Spending that asset output as XFER would destroy the asset, so skipping it is required. Doing it silently is not.

`sendfromaddress` (`src/wallet/rpcwallet.cpp` around line 615) has the same shape of bug for a partial send: it stops at the first prefix of UTXOs whose sum meets the amount, so later dust on that address stays behind. It also forces change back onto the source address (around line 603). Its comment / subtract-fee / estimate-mode arguments are read from the wrong indexes (around line 644), so a caller that passes those fields does not get what the help text describes. This branch does not change that RPC’s partial-send behavior. Send-all is a separate call.

### The fee and change on screen are not the ones that get signed

`CoinControlDialog::updateLabels` (around line 494) guesses 148 bytes per input and 34 bytes per output, always assumes a change output, and folds change into the fee when the change is below `MIN_CHANGE` and also dust. `CreateTransaction` (around line 3571) uses the real serialized size and only drops change that is dust at the discard rate. It does not use `MIN_CHANGE`. The labels are prefixed with ≈ because they are a different calculation from the transaction that is signed.

The Send page and the legacy balances send card (`src/qt/xcoinsend.cpp` around line 155) asked “Send this amount?” **before** `prepareTransaction`. The amount in that question did not include the fee or the change.

## Legacy UI bugs

These show up when Dark Mode is off, and a few of them also show up on the Balances page while Dark Mode is on.

| Where | What goes wrong |
| --- | --- |
| `src/qt/guiconstants.h` line 72, `STRING_LABEL_COLOR` | Hardcoded `color: #ffffff`. `sendcoinsdialog.cpp` (around line 227) and the asset dialogs paint their labels with it. In legacy light mode the card behind them is white (`PlatformStyle::WidgetBackGroundColor`), so the labels disappear. |
| `src/qt/guiconstants.h` line 28, `COLOR_NEGATIVE`, used at `transactiontablemodel.cpp` around line 643 | Outgoing amounts are white. On the light Activity list they vanish. The Balances page paints its own red and is fine. |
| `src/qt/overviewpage.cpp` around line 936, `darkstyle.qss` around line 190, `xpages.qss` around line 23 | The checked checkbox style is a solid fill and no check image. Coin control, and the dark-theme checkboxes, do not show a tick. |
| `src/qt/forms/overviewpage.ui` line 828 | `labelAlerts` starts visible with a black background and no text, so the legacy page opens with an empty black strip. |
| `src/qt/forms/overviewpage.ui` around line 48 | The balances row uses `SetMinAndMaxSize`, which pins that layout instead of letting it use the window. |
| `src/qt/sendcoinsdialog.cpp` around lines 905 and 931 | A valid custom change address is forced to `color:black`. In the default dark theme that label is invisible. |
| `src/qt/optionsmodel.cpp` around line 482 | Unchecking Dark Mode does not ask for a restart, so the legacy theme appears not to apply. |

The Balances page layout (two columns, balance card, assets, recent transactions, and the send card under the balance) is the one this branch keeps. The X pages are not restyled into it.

## What this branch changes

- Manual selection spends exactly the checked spendable XFER outputs, including dust, and no others. An asset output in the selection fails the send and is not spent.
- `listunspent` minimum and maximum amounts are applied. A coin the user checked is exempt so dust can still be selected.
- Coin-control totals come from `CreateTransaction` (unsigned) when the send form has real recipients, so the fee, change, and size match the signed transaction. The confirm step on Send and on Balances is shown after that transaction exists.
- **Send all from address** and **Consolidate** (Balances, Send, and RPC). Fee is taken from the amount. Every address that is spent is spent in full. Change, if any, goes to a fresh address. Asset outputs are never inputs. A set that would exceed the standard transaction size is split, with a preview of input count, fee, and result before signing.
- Legacy label color follows the theme. Outgoing amounts stay readable in light mode. Checkboxes use the existing check image. The empty alerts strip is hidden. Dark mode tells you to restart. The balances layout can use the window.
- Input size for coin control and for send-all / consolidate batching comes from the script plus `ExtraSigBytes()`. Nothing in that path assumes a 148-byte input, so a larger signature scheme can raise the estimate without a new batcher.
- Settings → Options → Display → **Lottery win notice** (default on) shows a short card with the amount and block. A desktop notification, which is the only path that can make a sound, is sent only when the tray icon is visible. The wallet does not play a sound of its own.

Default send (no coin control, no sweep) still uses the existing knapsack. It was not retuned.
