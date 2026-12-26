#!/usr/bin/env python3
# Copyright (c) 2026 The X Coin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""X Coin asset rules for the Ravencoin-derived functional tests.

Users cannot issue main (root) assets on X Coin. A node signed in with X claims one free identity root instead,
named after its handle in capitals, and issues sub-assets (ROOT/NAME, 100 XFER on regtest) and unique assets under it.
The test nodes run -xoauthmock=testnode<i>:verified, so node i claims "testnode<i>" (root TESTNODE<i>).
"""

# Burn addresses on regtest (src/chainparams.cpp, CRegTestParams)
ISSUE_ROOT_BURN = "yissueAssetXXXXXXXXXXXXXXXXXa53BzP"
REISSUE_BURN = "yReissueAssetXXXXXXXXXXXXXXXcgSAHx"
ISSUE_SUB_BURN = "yissueSubAssetXXXXXXXXXXXXXXXLKrKM"
ISSUE_UNIQUE_BURN = "yissueUniqueAssetXXXXXXXXXXXXYCYqw"
ISSUE_MSG_CHANNEL_BURN = "yissueMsgChanneLAssetXXXXXXXcMfYPL"
ISSUE_QUALIFIER_BURN = "yissueQuaLifierXXXXXXXXXXXXXXszhtz"
ISSUE_SUB_QUALIFIER_BURN = "yissueSubQuaLifierXXXXXXXXXXaJd6nj"
ISSUE_RESTRICTED_BURN = "yissueRestrictedXXXXXXXXXXXXWy4AP5"
ADD_TAG_BURN = "yaddTagBurnXXXXXXXXXXXXXXXXXVtnNZw"
GLOBAL_BURN = "ygLobaLBurnXXXXXXXXXXXXXXXXXcrYmcW"

# Burn amounts on regtest, in XFER
REISSUE_BURN_AMOUNT = 100
ISSUE_SUB_BURN_AMOUNT = 100
ISSUE_UNIQUE_BURN_AMOUNT = 5


def claim_identity_root(node, handle):
    """Claim the identity root of the node's X handle; it confirms in the next block. Returns the root's name."""
    node.linkxaccount(handle)
    return handle.upper()


def node_root(index):
    """The identity root test node <index> claims."""
    return "TESTNODE%d" % index


# Lottery payouts. Every test node runs -xoauthmock=testnode<i>:verified, so it holds a lottery seat (linked or not)
# and blocks keep paying it. Those coinbase outputs mature into the wallet 100 blocks later, so an exact balance
# check across generate() calls moves by whatever matured. Take a snapshot before and compare without the payouts
# that matured since.

def spendable(node):
    """The wallet's spendable coins by outpoint (txid, vout) -> amount."""
    return {(u['txid'], u['vout']): u['amount'] for u in node.listunspent()}


def balance_of(coins):
    """The total of a spendable() snapshot, rounded to satoshis."""
    return round(float(sum(coins.values())), 8)


def balance_without_payouts(node, before):
    """The node's spendable balance, leaving out lottery payouts (coinbase outputs) that were not in the snapshot
    <before>. Coins the wallet received or kept as change still count."""
    total = 0
    for outpoint, amount in spendable(node).items():
        if outpoint in before or not node.gettransaction(outpoint[0]).get('generated', False):
            total += amount
    return round(float(total), 8)
