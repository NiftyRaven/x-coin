// Copyright (c) 2009-2014 The Bitcoin Core developers
// Copyright (c) 2017-2019 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "uritests.h"

#include "guiutil.h"
#include "walletmodel.h"

#include <QUrl>

void URITests::uriTests()
{
    SendCoinsRecipient rv;
    QUrl uri;
    uri.setUrl(QString("raven:175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W?req-dontexist="));
    QVERIFY(!GUIUtil::parseRavenURI(uri, &rv));

    uri.setUrl(QString("raven:175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W?dontexist="));
    QVERIFY(GUIUtil::parseRavenURI(uri, &rv));
    QVERIFY(rv.address == QString("175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W"));
    QVERIFY(rv.label == QString());
    QVERIFY(rv.amount == 0);

    uri.setUrl(QString("raven:175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W?label=Wikipedia Example Address"));
    QVERIFY(GUIUtil::parseRavenURI(uri, &rv));
    QVERIFY(rv.address == QString("175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W"));
    QVERIFY(rv.label == QString("Wikipedia Example Address"));
    QVERIFY(rv.amount == 0);

    uri.setUrl(QString("raven:175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W?amount=0.001"));
    QVERIFY(GUIUtil::parseRavenURI(uri, &rv));
    QVERIFY(rv.address == QString("175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W"));
    QVERIFY(rv.label == QString());
    QVERIFY(rv.amount == 100000);

    uri.setUrl(QString("raven:175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W?amount=1.001"));
    QVERIFY(GUIUtil::parseRavenURI(uri, &rv));
    QVERIFY(rv.address == QString("175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W"));
    QVERIFY(rv.label == QString());
    QVERIFY(rv.amount == 100100000);

    uri.setUrl(QString("raven:175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W?amount=100&label=Wikipedia Example"));
    QVERIFY(GUIUtil::parseRavenURI(uri, &rv));
    QVERIFY(rv.address == QString("175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W"));
    QVERIFY(rv.amount == 10000000000LL);
    QVERIFY(rv.label == QString("Wikipedia Example"));

    uri.setUrl(QString("raven:175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W?message=Wikipedia Example Address"));
    QVERIFY(GUIUtil::parseRavenURI(uri, &rv));
    QVERIFY(rv.address == QString("175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W"));
    QVERIFY(rv.label == QString());

    QVERIFY(GUIUtil::parseRavenURI("raven://175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W?message=Wikipedia Example Address", &rv));
    QVERIFY(rv.address == QString("175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W"));
    QVERIFY(rv.label == QString());

    uri.setUrl(QString("raven:175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W?req-message=Wikipedia Example Address"));
    QVERIFY(GUIUtil::parseRavenURI(uri, &rv));

    uri.setUrl(QString("raven:175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W?amount=1,000&label=Wikipedia Example"));
    QVERIFY(!GUIUtil::parseRavenURI(uri, &rv));

    uri.setUrl(QString("raven:175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W?amount=1,000.0&label=Wikipedia Example"));
    QVERIFY(!GUIUtil::parseRavenURI(uri, &rv));

    // PayJoin (BIP 78): pj= is kept (decoded), pjos=0 forbids output substitution
    uri.setUrl(QString("raven:175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W?amount=1&pj=http%3A%2F%2F127.0.0.1%3A8770%2Fpj%2Fab%3Fx%3D1&pjos=0"));
    QVERIFY(GUIUtil::parseRavenURI(uri, &rv));
    QCOMPARE(rv.payjoinEndpoint, QString("http://127.0.0.1:8770/pj/ab?x=1"));
    QVERIFY(!rv.fPayjoinOutputSubstitution);
    QVERIFY(rv.amount == 100000000);
    // and back: the formatted URI parses to the same endpoint
    QVERIFY(GUIUtil::parseRavenURI(GUIUtil::formatRavenURI(rv), &rv));
    QCOMPARE(rv.payjoinEndpoint, QString("http://127.0.0.1:8770/pj/ab?x=1"));
    QVERIFY(!rv.fPayjoinOutputSubstitution);

    uri.setUrl(QString("raven:175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W?pj=http://127.0.0.1/pj"));
    QVERIFY(GUIUtil::parseRavenURI(uri, &rv));
    QCOMPARE(rv.payjoinEndpoint, QString("http://127.0.0.1/pj"));
    QVERIFY(rv.fPayjoinOutputSubstitution);

    uri.setUrl(QString("raven:175tWpb8K1S7NmH4Zx6rewF9WQrcZv245W?amount=1"));
    QVERIFY(GUIUtil::parseRavenURI(uri, &rv));
    QVERIFY(rv.payjoinEndpoint.isEmpty());
}
