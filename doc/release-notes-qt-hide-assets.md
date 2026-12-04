Qt: hide assets
---------------

The asset list of the overview has "Hide Asset" in its right-click menu (upstream #432, which asked for a way to
get rid of unwanted assets sent to an address). A hidden asset stays in the wallet; nothing is sent or burned.
"Show Hidden Assets" in the same menu lists them again, and "Show Asset Again" takes one off the list. The list
is kept in the settings (`hiddenAssets`), for all wallets. Burning an asset is still a transfer to the burn
address, which the hide list does not do on purpose.

No RPC change; Electrum and ElectrumX need no counterpart.
