#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""A wallet whose first start is interrupted.

1. The node is stopped hard while it fills the key pool of a new wallet. The BIP39 words and seed are saved before
   that, so the wallet loads whole: its words give its keys, and it can be encrypted.
2. data/wallet_no_bip39.dat.gz was made by the code before this change, stopped the same way and started once more:
   a BIP44 wallet without its words and seed. On load it gets new words, keeps every key it had, hands out only keys
   from the new words, and can be encrypted.
"""

import gzip
import os
import shutil
import tempfile

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_greater_than_or_equal, wait_until

# In the fixture: an address it handed out, and how many HD keys it holds.
# The fixture wallet was made by a Ravencoin-based build; this is its address n3UErbJ9jmSSmiE6ZeibuayUvRUuuNRMY4 (same key
# hash) with X Coin's regtest prefix, which is what validateaddress on X Coin takes.
FIXTURE_ADDRESS = 'yiGjQjwWKzsrVHGcGpNqyDsJB3xGVqs4K4'
FIXTURE_KEYS = 170


class WalletInterruptedFirstStartTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2
        self.extra_args = [[], []]

    def setup_network(self):
        self.add_nodes(self.num_nodes, self.extra_args)
        self.start_node(1)

    def debug_log(self, node):
        with open(os.path.join(node.datadir, 'regtest', 'debug.log'), encoding='utf-8') as f:
            return f.read()

    def kill(self, node):
        node.process.kill()
        node.process.wait(timeout=60)
        node.running = False
        node.process = None
        node.rpc_connected = False
        node.rpc = None

    def wallet_dir(self, node):
        return os.path.join(node.datadir, 'regtest')

    def remove_wallet(self, node):
        os.remove(os.path.join(self.wallet_dir(node), 'wallet.dat'))
        shutil.rmtree(os.path.join(self.wallet_dir(node), 'database'), ignore_errors=True)

    def words_give_keys_of(self, words, node):
        """A wallet made from words on node 1 has the keys node holds, and node hands out keys from words."""
        restore = self.nodes[1]
        self.stop_node(1)
        self.remove_wallet(restore)
        self.start_node(1, ['-mnemonic=' + words])
        assert_equal(restore.getmywords()['word_list'], words)
        assert node.validateaddress(restore.getnewaddress())['ismine']
        assert restore.validateaddress(node.getnewaddress())['ismine']

    def run_test(self):
        node = self.nodes[0]

        self.log.info("Stop a new wallet hard while it fills its key pool")
        node.start(['-keypool=200000'])
        wait_until(lambda: os.path.exists(os.path.join(self.wallet_dir(node), 'debug.log'))
                   and 'BIP39 words and seed saved' in self.debug_log(node), err_msg='BIP39 data saved', timeout=120)
        self.kill(node)
        assert 'keypool added' not in self.debug_log(node)

        self.start_node(0)
        words = node.getmywords()['word_list']
        assert_equal(len(words.split(' ')), 12)
        assert 'made new ones' not in self.debug_log(node) and 'computed it from the saved words' not in self.debug_log(node)
        self.words_give_keys_of(words, node)
        node.node_encrypt_wallet('first passphrase')
        self.start_node(0)
        assert 'unlocked_until' in node.getwalletinfo()

        self.log.info("Load a wallet left without its words and seed by the code before this change")
        self.stop_node(0)
        self.remove_wallet(node)
        with gzip.open(os.path.join(os.path.dirname(os.path.realpath(__file__)), 'data', 'wallet_no_bip39.dat.gz')) as f, \
                open(os.path.join(self.wallet_dir(node), 'wallet.dat'), 'wb') as out:
            shutil.copyfileobj(f, out)
        # The node warns on stderr; the test runner takes anything there for a failure.
        with tempfile.TemporaryFile() as warning:
            self.start_node(0, stderr=warning)
            warning.seek(0)
            assert "The wallet's recovery words were never saved" in warning.read().decode('utf-8')
        assert 'the BIP39 words and seed were missing; made new ones' in self.debug_log(node)
        new_words = node.getmywords()['word_list']
        assert_equal(len(new_words.split(' ')), 12)

        # Every key stays.
        assert node.validateaddress(FIXTURE_ADDRESS)['ismine']
        dump = os.path.join(self.wallet_dir(node), 'dump.txt')
        node.dumpwallet(dump)
        with open(dump, encoding='utf-8') as f:
            hd_keys = sum(1 for line in f if 'hdkeypath=m' in line)
        assert_greater_than_or_equal(hd_keys, FIXTURE_KEYS)

        # New keys come from the new words only.
        self.words_give_keys_of(new_words, node)

        # And it can be encrypted.
        node.node_encrypt_wallet('second passphrase')
        self.start_node(0)
        assert 'unlocked_until' in node.getwalletinfo()


if __name__ == '__main__':
    WalletInterruptedFirstStartTest().main()
