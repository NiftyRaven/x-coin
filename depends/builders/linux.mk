# GCC 15 compiles C as gnu23 by default, which several packages are too old for.
build_linux_CFLAGS = -O2 -std=gnu17
build_linux_SHA256SUM = sha256sum
build_linux_DOWNLOAD = curl --location --fail --connect-timeout $(DOWNLOAD_CONNECT_TIMEOUT) --retry $(DOWNLOAD_RETRIES) -o
