#!/usr/bin/env python3
# Copyright (c) 2017 The Bitcoin Core developers
# Copyright (c) 2017-2020 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Testing unique asset use cases"""

import random
from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_contains, assert_does_not_contain_key, assert_equal, assert_raises_rpc_error
from test_framework.xcoin_assets import claim_identity_root


def gen_root_asset_name(identity_root):
    """X Coin: users cannot issue main assets, so the "root" of a unique asset here is a sub-asset of the node's
    identity root (ROOT/NAME#TAG). Short enough that the longest unique name stays within the 32-character limit."""
    size = random.randint(3, 8)
    name = ""
    for _ in range(1, size + 1):
        ch = random.randint(65, 65 + 25)
        name += chr(ch)
    return identity_root + "/" + name


def gen_unique_asset_name(root):
    tag_ab = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789@$%&*()[]{}_.?-:"
    name = root + "#"
    tag_size = random.randint(1, 12)
    for _ in range(1, tag_size + 1):
        tag_c = tag_ab[random.randint(0, len(tag_ab) - 1)]
        name += tag_c
    return name


class UniqueAssetTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 3
        self.extra_args = [['-assetindex'], ['-assetindex'], ['-assetindex']]

    def activate_assets(self):
        self.log.info("Generating RVN for node[0] and activating assets...")
        n0 = self.nodes[0]
        n0.generate(432)
        self.sync_all()
        assert_equal("active", n0.getblockchaininfo()['bip9_softforks']['assets']['status'])
        # X Coin: each node claims the identity root of its X handle
        self.roots = [claim_identity_root(self.nodes[i], "testnode%d" % i) for i in range(2)]
        n0.sendtoaddress(self.nodes[1].getnewaddress(), 1000)
        n0.generate(1)
        self.sync_all()

    def issue_one(self):
        self.log.info("Issuing a unique asset...")
        n0 = self.nodes[0]
        root = gen_root_asset_name(self.roots[0])
        n0.issue(asset_name=root)
        n0.generate(1)
        asset_name = gen_unique_asset_name(root)
        n0.issue(asset_name=asset_name)
        n0.generate(1)
        assert_equal(1, n0.listmyassets()[asset_name])

    def issue_invalid(self):
        self.log.info("Trying some invalid calls...")
        n0, n1 = self.nodes[0], self.nodes[1]
        n1.generate(10)
        self.sync_all()
        root = gen_root_asset_name(self.roots[0])
        asset_name = gen_unique_asset_name(root)

        # no root
        assert_raises_rpc_error(-32600, f"Wallet doesn't have asset: {root}!", n0.issue, asset_name)

        # don't own root: n0 issues it and hands its owner token to n1
        n0.issue(root)
        n0.generate(1)
        n0.transfer(f"{root}!", 1, n1.getnewaddress())
        n0.generate(1)
        self.sync_all()
        assert_contains(root, n0.listassets())
        assert_raises_rpc_error(-32600, f"Wallet doesn't have asset: {root}!", n0.issue, asset_name)
        # X Coin: holding the owner token isn't enough for n1 either, uniques go under the issuer's own identity root
        assert_raises_rpc_error(-8, f"Subs and uniques can only be issued under your signed-in main asset ({self.roots[1]})", n1.issue, asset_name)
        n1.transfer(f"{root}!", 1, n0.getnewaddress())
        n1.generate(1)
        self.sync_all()

        # bad qty
        assert_raises_rpc_error(-8, "Invalid parameters for issuing a unique asset.", n0.issue, asset_name, 2)

        # bad units
        assert_raises_rpc_error(-8, "Invalid parameters for issuing a unique asset.", n0.issue, asset_name, 1, "", "", 1)

        # reissuable
        assert_raises_rpc_error(-8, "Invalid parameters for issuing a unique asset.", n0.issue, asset_name, 1, "", "", 0, True)

        # already exists
        n0.issue(asset_name)
        n0.generate(1)
        self.sync_all()
        assert_raises_rpc_error(-8, f"Invalid parameter: asset_name '{asset_name}' has already been used", n0.issue, asset_name)

    def issue_unique_test(self):
        self.log.info("Testing issueunique RPC...")
        n0, n1 = self.nodes[0], self.nodes[1]
        n0.sendtoaddress(n1.getnewaddress(), 501)

        root = gen_root_asset_name(self.roots[0])
        n0.issue(asset_name=root)
        asset_tags = ["first", "second"]
        ipfs_hashes = ["QmWWQSuPMS6aXCbZKpEjPHPUZN2NjB3YrhJTHsV4X3vb2t"] * len(asset_tags)
        n0.issueunique(root, asset_tags, ipfs_hashes)
        block_hash = n0.generate(1)[0]

        asset_name = ""
        for tag in asset_tags:
            asset_name = f"{root}#{tag}"
            assert_equal(1, n0.listmyassets()[asset_name])
            assert_equal(1, n0.listassets(asset_name, True)[asset_name]['has_ipfs'])
            assert_equal(ipfs_hashes[0], n0.listassets(asset_name, True)[asset_name]['ipfs_hash'])

        # invalidate
        n0.invalidateblock(block_hash)
        assert (root in n0.listmyassets())
        assert_does_not_contain_key(asset_name, n0.listmyassets(asset="*", verbose=False, count=100000, start=0, confs=1))

        # reconsider
        n0.reconsiderblock(block_hash)
        assert_contains(root, n0.listmyassets())
        assert_contains(asset_name, n0.listmyassets())

        # root doesn't exist
        missing_asset = self.roots[0] + "/VAPOUR"
        assert_raises_rpc_error(-32600, f"Wallet doesn't have asset: {missing_asset}!", n0.issueunique, missing_asset, asset_tags)

        # don't own root (X Coin: it is under another user's identity root, which the RPC refuses first)
        others_asset = self.roots[1] + "/VAPOUR"
        n1.issue(others_asset)
        n1.generate(1)
        self.sync_all()
        assert_contains(others_asset, n0.listassets())
        assert_raises_rpc_error(-8, f"Subs and uniques can only be issued under your signed-in main asset ({self.roots[0]})", n0.issueunique, others_asset, asset_tags)

    def run_test(self):
        self.activate_assets()
        self.issue_unique_test()
        self.issue_one()
        self.issue_invalid()


if __name__ == '__main__':
    UniqueAssetTest().main()
