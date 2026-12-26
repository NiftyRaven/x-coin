#!/usr/bin/env python3
# Copyright (c) 2017 The Bitcoin Core developers
# Copyright (c) 2017-2020 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""
Testing messaging
"""

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error, assert_contains, assert_does_not_contain, assert_contains_pair, connect_nodes_bi

class MessagingTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 3
        self.extra_args = [['-assetindex'], ['-assetindex'], ['-assetindex']]

    def activate_messaging(self):
        self.log.info("Generating XFER for node[0] and activating messaging...")
        n0 = self.nodes[0]

        n0.generate(1)
        self.sync_all()
        n0.generate(431)
        self.sync_all()
        assert_equal("active", n0.getblockchaininfo()['bip9_softforks']['messaging_restricted']['status'])

    def test_messaging(self):
        self.log.info("Testing messaging!")
        n0, n1 = self.nodes[0], self.nodes[1]

        # X Coin: nobody issues a root. Node 0 is signed in as testnode0 (-xoauthmock) and
        # linkxaccount assigns its identity root TESTNODE0 and the owner token TESTNODE0!.
        asset_name = "TESTNODE0"
        owner_name = "TESTNODE0!"
        spam_parent = "TESTNODE0/SPAM"
        spam_name = "TESTNODE0/SPAM/JUNK"
        news_name = "TESTNODE0/NEWS"
        channel_one = "TESTNODE0~ONE"
        channel_two = "TESTNODE0~TWO"
        ipfs_hash = "QmZPGfJojdTzaqCWJu2m3krark38X1rqEHBo4SjeqHKB26"

        # the identity root comes first: channels hang off it
        assert_raises_rpc_error(-8, "Claim your main asset first", n0.issue, channel_one)

        assert_equal(asset_name, n0.linkxaccount()["asset"])
        n0.generate(1)
        n0.issue(channel_one)
        n0.issue(channel_two)
        n0.issue(spam_parent, 100)
        # the identity root is one unit: a holder of its sub is subscribed to TESTNODE0!
        n0.issue(news_name, 100)
        n0.generate(1)
        # the spam is a sub of a sub: its channel is TESTNODE0/SPAM!
        n0.issue(spam_name, 100)

        n0.generate(1)
        self.sync_all()

        # you're auto-subscribed to your own channels
        n0_channels = n0.viewallmessagechannels()
        assert_contains(owner_name, n0_channels)
        assert_contains(channel_one, n0_channels)
        assert_contains(channel_two, n0_channels)

        # n1 subscribes to owner and channel one
        assert_equal([], n1.viewallmessagechannels())
        n1.subscribetochannel(owner_name)
        n1.subscribetochannel(channel_one)
        n1_channels = n1.viewallmessagechannels()
        assert_contains(owner_name, n1_channels)
        assert_contains(channel_one, n1_channels)
        assert_does_not_contain(channel_two, n1_channels)

        # n0 sends a message on owner
        n0.sendmessage(owner_name, ipfs_hash)
        n0.generate(1)
        self.sync_all()

        # n1 views then clears messages
        n1_messages = n1.viewallmessages()
        assert_equal(1, len(n1_messages))
        message = n1_messages[0]
        assert_contains_pair("Asset Name", owner_name, message)
        assert_contains_pair("Message", ipfs_hash, message)
        n1.clearmessages()
        n1_messages = n1.viewallmessages()
        assert_equal(0, len(n1_messages))

        # n0 sends more messages on channels one and two
        txid = n0.sendmessage(channel_one, ipfs_hash)[0]
        n0.sendmessage(channel_two, ipfs_hash)
        n0.generate(1)
        self.sync_all()

        # n1 views then clears messages
        n1_messages = n1.viewallmessages()
        assert_equal(1, len(n1_messages))
        message = n1_messages[0]
        assert_contains_pair("Asset Name", channel_one, message)
        assert_contains_pair("Message", ipfs_hash, message)
        n1.clearmessages()
        n1_messages = n1.viewallmessages()
        assert_equal(0, len(n1_messages))

        # a txid is a message too
        assert "txid (64 hex characters)" in n0.help("sendmessage")
        n0.sendmessage(channel_one, txid)
        n0.generate(1)
        self.sync_all()
        n1_messages = n1.viewallmessages()
        assert_equal(1, len(n1_messages))
        assert_contains_pair("Message", txid, n1_messages[0])
        n1.clearmessages()
        assert_raises_rpc_error(-32602, "Invalid IPFS/Txid hash", n0.sendmessage, channel_one, "z" * 64)
        # these used to be sent without their message: 0 is not in base58, and 46 hex characters are no IPFS hash
        assert_raises_rpc_error(-32602, "Invalid IPFS/Txid hash", n0.sendmessage, channel_one, ipfs_hash[:-1] + "0")
        assert_raises_rpc_error(-32602, "Invalid IPFS/Txid hash", n0.sendmessage, channel_one, "a" * 46)
        assert_raises_rpc_error(-32602, "Invalid IPFS/Txid hash", n0.transfer, asset_name, 1, n0.getnewaddress(), ipfs_hash[:-1] + "0")
        assert_raises_rpc_error(-8, "would already have expired", n0.sendmessage, channel_one, ipfs_hash, 15863654)
        assert_raises_rpc_error(-32602, "must be 64 characters", n0.sendmessage, channel_one, txid[:-1])

        # n1 unsubscribes
        n1.unsubscribefromchannel(owner_name)
        n1.unsubscribefromchannel(channel_one)
        assert_equal(0, len(n1.viewallmessagechannels()))

        # auto-subscribe / spam protection (first address use only)
        addr1 = n1.getnewaddress()
        n0.transfer(news_name, 10, addr1)
        n0.generate(1)
        self.sync_all()
        n0.transfer(spam_name, 10, addr1)
        n1_channels = n1.viewallmessagechannels()
        assert_equal(1, len(n1_channels))
        assert_contains(owner_name, n1_channels)
        assert_does_not_contain(spam_parent + "!", n1_channels)
        n1.unsubscribefromchannel(owner_name)

        # pre-existing messages (don't see w/o rescan)
        assert_equal(0, len(n1.viewallmessages()))
        n0.sendmessage(channel_two, ipfs_hash)
        n0.generate(1)
        self.sync_all()
        assert_equal(0, len(n1.viewallmessages()))
        n1.subscribetochannel(channel_two)
        assert_equal(0, len(n1.viewallmessages()))
        n0.sendmessage(channel_two, ipfs_hash)
        n0.generate(1)
        self.sync_all()
        assert_equal(1, len(n1.viewallmessages()))
        assert_contains_pair("Asset Name", channel_two, n1.viewallmessages()[0])
        n1.clearmessages()
        n1.unsubscribefromchannel(channel_two)


    def reconnect_node_1(self):
        connect_nodes_bi(self.nodes, 0, 1)
        connect_nodes_bi(self.nodes, 1, 2)

    def test_status(self):
        self.log.info("Testing the status of messages, and messaging after a restart...")
        n0, n1 = self.nodes[0], self.nodes[1]
        owner_name = "TESTNODE0!"
        ipfs_hash = "QmZPGfJojdTzaqCWJu2m3krark38X1rqEHBo4SjeqHKB26"

        n1.clearmessages()
        # the name of an asset, or of a restricted asset, stands for its owner token
        assert_equal("Subscribed to channel: " + owner_name, n1.subscribetochannel("TESTNODE0"))
        assert_equal("Subscribed to channel: " + owner_name, n1.subscribetochannel("$TESTNODE0"))
        assert_raises_rpc_error(-8, "Channel Name must be a owner asset", n1.subscribetochannel, "#QUALIFIER")
        assert_raises_rpc_error(-8, "Channel Name is not valid", n1.subscribetochannel, "testnode0")

        expire_time = n0.getblock(n0.getbestblockhash())['time'] + 100000
        txid = n0.sendmessage(owner_name, ipfs_hash, expire_time)[0]
        n0.generate(1)
        self.sync_all()
        message = n1.viewallmessages()[0]
        assert_equal(txid, message["Txid"])
        assert_equal(n0.getblock(n0.getbestblockhash())['time'], message["Timestamp"])
        assert_equal(expire_time, message["Expire Timestamp"])
        assert_equal(False, message["Expired"])
        assert_equal("UNREAD", message["Status"])
        assert_equal(ipfs_hash, n1.decoderawtransaction(n1.getrawtransaction(txid))["vout"][message["Vout"]]["scriptPubKey"]["asset"]["message"])

        assert_raises_rpc_error(-8, "Invalid status", n1.setmessagestatus, txid, message["Vout"], "read")
        assert_raises_rpc_error(-8, "Invalid status", n1.setmessagestatus, txid, message["Vout"], "ORPHAN")
        assert_raises_rpc_error(-5, "No such message", n1.setmessagestatus, txid, message["Vout"] + 10, "READ")
        assert_raises_rpc_error(-8, "vout must be positive", n1.setmessagestatus, txid, -1, "READ")
        assert_equal("READ", n1.setmessagestatus(txid, message["Vout"], "READ"))
        assert_equal("READ", n1.viewallmessages()[0]["Status"])

        self.log.info("The status, the channels and what was unsubscribed survive a restart...")
        n1.subscribetochannel("TESTNODE0~TWO")
        self.restart_node(1, ['-assetindex'])
        n1.unsubscribefromchannel("TESTNODE0~TWO")
        assert_equal("READ", n1.viewallmessages()[0]["Status"])
        # a flush empties the caches
        n1.gettxoutsetinfo()
        assert_equal([owner_name], n1.viewallmessagechannels())
        self.reconnect_node_1()
        n0.sendmessage("TESTNODE0~TWO", ipfs_hash)
        n0.generate(1)
        self.sync_all()
        assert_equal(1, len(n1.viewallmessages()))

        self.log.info("A reorganisation orphans the message, a new block restores it...")
        n1.invalidateblock(n1.getblockhash(message["Block Height"]))
        assert_equal("ORPHAN", n1.viewallmessages()[0]["Status"])
        assert_raises_rpc_error(-5, "orphaned", n1.setmessagestatus, txid, message["Vout"], "READ")
        n1.reconsiderblock(n0.getblockhash(message["Block Height"]))
        self.sync_all()
        # unread again if the orphaned message was written to the database meanwhile
        assert n1.viewallmessages()[0]["Status"] in ("READ", "UNREAD")

        self.log.info("Messaging can be disabled without giving the option a value...")
        self.restart_node(1, ['-assetindex', '-disablemessaging'])
        for call in (n1.viewallmessages, n1.viewallmessagechannels, n1.clearmessages):
            assert_raises_rpc_error(-20, "Messaging is disabled", call)
        assert_raises_rpc_error(-20, "Messaging is disabled", n1.subscribetochannel, owner_name)
        assert_raises_rpc_error(-20, "Messaging is disabled", n1.setmessagestatus, txid, message["Vout"], "READ")
        self.restart_node(1, ['-assetindex'])
        assert_equal(1, len(n1.viewallmessages()))
        self.reconnect_node_1()

    def test_scan(self):
        self.log.info("Testing the scans for messages and channels...")
        n0, n2 = self.nodes[0], self.nodes[2]
        ipfs_hash = "QmZPGfJojdTzaqCWJu2m3krark38X1rqEHBo4SjeqHKB26"

        n0.issue("TESTNODE0/SCAN", 100)
        n0.generate(1)
        n0.issue("TESTNODE0/SCAN~NEWS")
        n0.generate(1)
        # node 2 isn't subscribed to anything
        self.sync_all()
        assert_equal([], n2.viewallmessagechannels())
        # a transfer of the token with a message to another address is not a message
        n0.transfer("TESTNODE0/SCAN~NEWS", 1, n0.getnewaddress(), ipfs_hash)
        n0.generate(1)
        txid = n0.sendmessage("TESTNODE0/SCAN~NEWS", ipfs_hash)[0]
        n0.generate(1)
        height = n0.getblockcount()
        owner_txid = n0.sendmessage("TESTNODE0/SCAN", ipfs_hash)[0]
        n0.generate(1)
        self.sync_all()
        assert_equal([], n2.viewallmessages())

        assert_raises_rpc_error(-8, "Not subscribed to channel: TESTNODE0/SCAN~NEWS", n2.scanmessages, "TESTNODE0/SCAN~NEWS")
        assert_equal(0, n2.scanmessages())
        n2.subscribetochannel("TESTNODE0/SCAN~NEWS")
        n2.subscribetochannel("TESTNODE0/SCAN")
        assert_raises_rpc_error(-8, "out of range", n2.scanmessages, "TESTNODE0/SCAN~NEWS", n2.getblockcount() + 1)
        assert_raises_rpc_error(-8, "out of range", n2.scanmessages, "TESTNODE0/SCAN~NEWS", -1)
        assert_equal(0, n2.scanmessages("TESTNODE0/SCAN~NEWS", height + 1))
        assert_equal(1, n2.scanmessages("TESTNODE0/SCAN~NEWS", height))
        assert_equal(txid, n2.viewallmessages()[0]["Txid"])
        assert_equal(height, n2.viewallmessages()[0]["Block Height"])
        assert_equal(n0.getblock(n0.getblockhash(height))['time'], n2.viewallmessages()[0]["Timestamp"])
        # what is stored isn't found again, and keeps its status
        n2.setmessagestatus(txid, n2.viewallmessages()[0]["Vout"], "HIDDEN")
        assert_equal(1, n2.scanmessages())
        assert_equal({txid: "HIDDEN", owner_txid: "UNREAD"}, {m["Txid"]: m["Status"] for m in n2.viewallmessages()})
        assert_equal(0, n2.scanmessages())
        assert_equal("Erased 2 Messages from the database and cache", n2.clearmessages())
        assert_equal(2, n2.scanmessages())
        # the same as what node 0 stored when the blocks were connected
        assert_equal([m for m in n0.viewallmessages() if m["Asset Name"].startswith("TESTNODE0/SCAN")], n2.viewallmessages())

        # a wallet finds the channels of the assets that it was sent
        n2.unsubscribefromchannel("TESTNODE0/SCAN")
        n2.unsubscribefromchannel("TESTNODE0/SCAN~NEWS")
        n0.transfer("TESTNODE0/SCAN", 10, n2.getnewaddress())
        n0.generate(1)
        self.sync_all()
        # the holder of a sub is subscribed to the owner token of its parent, the identity root
        assert_equal(["TESTNODE0!"], n2.viewallmessagechannels())
        n2.unsubscribefromchannel("TESTNODE0")
        assert_equal([], n2.scanmessagechannels())  # the address can't subscribe the wallet again
        before = n0.viewallmessagechannels()
        for name in before:
            n0.unsubscribefromchannel(name)
        assert_equal(before, n0.scanmessagechannels())
        assert_equal(before, n0.viewallmessagechannels())
        assert_equal([], n0.scanmessagechannels())

    def run_test(self):
        self.activate_messaging()
        self.test_messaging()
        self.test_status()
        self.test_scan()


if __name__ == '__main__':
    MessagingTest().main()
