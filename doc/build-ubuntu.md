Build instructions for X Coin on Ubuntu
========================================

For Ubuntu 24.04 LTS (GCC 13, Boost 1.83, OpenSSL 3.0) and Ubuntu 26.04 LTS (GCC 15, Boost 1.90,
OpenSSL 3.5). The minimum versions are Boost 1.74 and miniupnpc API 17 (2.1).

This method uses the libraries of the distribution and gives you shared binaries for your own machine. Only
Berkeley DB 4.8 is built separately. For static release binaries, Windows and macOS builds, see
[depends/README.md](../depends/README.md).

Install the dependencies
------------------------

Both 24.04 and 26.04:

    sudo apt install build-essential autoconf automake libtool pkg-config bsdextrautils python3 curl git \
        libssl-dev libevent-dev libminiupnpc-dev libzmq3-dev \
        libboost-dev libboost-chrono-dev libboost-filesystem-dev libboost-program-options-dev \
        libboost-test-dev libboost-thread-dev

Ubuntu 24.04 only (since Boost 1.89, Boost.System has no library):

    sudo apt install libboost-system-dev

For the GUI, also on both:

    sudo apt install qtbase5-dev qttools5-dev qttools5-dev-tools libqrencode-dev libprotobuf-dev protobuf-compiler

Directory structure
-------------------
X Coin sources in `$HOME/src`

Berkeley DB will be installed to `$HOME/src/db4`

X Coin
-------

Start in `$HOME`. Make the directory for sources and go into it.

    mkdir src
    cd src

__Download the X Coin source.__

    git clone https://github.com/NiftyRaven/x-coin
    cd x-coin
    git checkout develop

__Download and build Berkeley DB 4.8__

    contrib/install_db4.sh ../

The wallet needs version 4.8 so that wallet.dat files can be moved between builds. To use the distribution's
Berkeley DB 5.3 instead, install `libdb5.3++-dev` and pass `--with-incompatible-bdb` to configure.

__The build process:__

    ./autogen.sh
    export BDB_PREFIX=$HOME/src/db4
    ./configure BDB_LIBS="-L${BDB_PREFIX}/lib -ldb_cxx-4.8" BDB_CFLAGS="-I${BDB_PREFIX}/include" --prefix=/usr/local
    make -j8

Adjust `-j8` to the number of build threads you want. Useful configure options:

- `--without-gui` builds only the daemon and the command line tools
- `--disable-wallet` builds without a wallet; Berkeley DB is not needed then
- `--enable-debug` builds with symbols for debugging

__Run the unit tests:__

    make check

You can now start xcoin-qt from the build directory.

    src/qt/xcoin-qt

xcoind and xcoin-cli are in `src/`.

__Optional:__

    sudo make install

This installs the binaries to `/usr/local/bin` (if this prefix was used above).
