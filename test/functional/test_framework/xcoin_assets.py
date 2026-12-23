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
