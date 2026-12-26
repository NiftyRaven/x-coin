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

    // X Coin's own scheme: xcoin: is what the wallet writes; raven: stays readable
    uri.setUrl(QString("xcoin:XrAZczZEFXqjyc5XTes1pQAkHDSAyDLkKi?amount=1.5&label=X Coin Example"));
    QVERIFY(GUIUtil::parseRavenURI(uri, &rv));
    QVERIFY(rv.address == QString("XrAZczZEFXqjyc5XTes1pQAkHDSAyDLkKi"));
    QVERIFY(rv.amount == 150000000);
    QVERIFY(rv.label == QString("X Coin Example"));

    uri.setUrl(QString("xcoin:XrAZczZEFXqjyc5XTes1pQAkHDSAyDLkKi?req-dontexist="));
    QVERIFY(!GUIUtil::parseRavenURI(uri, &rv));

    // xcoin:// (as some apps and OSes write it): the address keeps its case, Qt would lower-case it as a host
    // (Ravencoin f4f6b65f3: the prefix is 8 characters, for both xcoin:// and raven://)
    QVERIFY(GUIUtil::parseRavenURI("xcoin://XrAZczZEFXqjyc5XTes1pQAkHDSAyDLkKi?message=X Coin Example Address", &rv));
    QVERIFY(rv.address == QString("XrAZczZEFXqjyc5XTes1pQAkHDSAyDLkKi"));
    QVERIFY(rv.message == QString("X Coin Example Address"));

    QVERIFY(GUIUtil::parseRavenURI("XCOIN://XrAZczZEFXqjyc5XTes1pQAkHDSAyDLkKi?amount=0.001", &rv));
    QVERIFY(rv.address == QString("XrAZczZEFXqjyc5XTes1pQAkHDSAyDLkKi"));
    QVERIFY(rv.amount == 100000);

    // a trailing slash some OSes add is dropped
    QVERIFY(GUIUtil::parseRavenURI("xcoin://XrAZczZEFXqjyc5XTes1pQAkHDSAyDLkKi/", &rv));
    QVERIFY(rv.address == QString("XrAZczZEFXqjyc5XTes1pQAkHDSAyDLkKi"));

    // other coins' schemes are not ours
    QVERIFY(!GUIUtil::parseRavenURI("bitcoin:XrAZczZEFXqjyc5XTes1pQAkHDSAyDLkKi", &rv));
}
