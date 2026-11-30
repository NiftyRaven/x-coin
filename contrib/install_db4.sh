#!/usr/bin/env bash
# Copyright (c) 2017-2019 The Bitcoin Core developers
# Copyright (c) 2025 The Echelon Technology Group developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

# Install libdb4.8 (Berkeley DB v4.8.30).

set -e
export LC_ALL=C

# Color codes for output
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
PURPLE='\033[0;35m'
NC='\033[0m' # No Color

# Function to print colored output
print_status() {
    echo -e "${GREEN}[+]${NC} $1"
}

print_error() {
    echo -e "${RED}[!]${NC} $1"
}

print_warning() {
    echo -e "${YELLOW}[*]${NC} $1"
}

# Check if running as root
if [ "$EUID" -eq 0 ]; then
   print_warning "Running as root. This is not recommended."
fi

# Parse command line arguments
if [ -z "${1}" ]; then
  echo "Usage: $0 <base-dir> [<extra-bdb-configure-flag> ...]"
  echo
  echo "Must specify a single argument: the directory in which db4 will be built."
  echo "This is probably \`pwd\` if you're at the root of the X Coin repository."
  echo
  echo "Example: $0 /home/user/x-coin"
  exit 1
fi

# Expand path function
expand_path() {
  cd "${1}" && pwd -P
}

# Set up variables
BDB_PREFIX="$(expand_path ${1})/db4"
shift
BDB_VERSION='db-4.8.30.NC'
BDB_VERSION_ZIP='db-4.8.30'  # ZIP file has different naming
BDB_HASH='12edc0df75bf9abd7f82f821795bcee50f42cb2e5f76a6a281b85732798364ef'
BDB_HASH_ZIP='4f538b56681a871cc71658ed9a6120081b74b474eaa73ba2c958abea04cc98ce'  # ZIP has different hash
BDB_URL="https://download.oracle.com/berkeley-db/${BDB_VERSION}.tar.gz"
BDB_URL_ZIP="https://download.oracle.com/berkeley-db/${BDB_VERSION_ZIP}.zip"

# Allow user to specify format preference via environment variable
USE_ZIP=${USE_ZIP:-false}

print_status "Berkeley DB 4.8.30 installation starting..."
print_status "Installation prefix: ${BDB_PREFIX}"

# Helper functions
check_exists() {
  command -v "$1" >/dev/null 2>&1
}

sha256_check() {
  if check_exists sha256sum; then
    echo "${1}  ${2}" | sha256sum -c
  elif check_exists sha256; then
    if [ "$(uname)" = "FreeBSD" ]; then
      sha256 -c "${1}" "${2}"
    else
      echo "${1}  ${2}" | sha256 -c
    fi
  else
    echo "${1}  ${2}" | shasum -a 256 -c
  fi
}

http_get() {
  if [ -f "${2}" ]; then
    print_status "File ${2} already exists; not downloading again"
  elif check_exists curl; then
    curl --insecure --retry 5 "${1}" -o "${2}"
  else
    wget --no-check-certificate "${1}" -O "${2}"
  fi

  sha256_check "${3}" "${2}"
}

# Install dependencies if needed
print_status "Checking for required tools..."
if ! check_exists make; then
    print_error "make not found. Please install build-essential"
    exit 1
fi

if ! check_exists g++; then
    print_error "g++ not found. Please install build-essential"
    exit 1
fi

# Create prefix directory
mkdir -p "${BDB_PREFIX}"

# Download and extract
if [ "${USE_ZIP}" = "true" ]; then
    print_status "Downloading Berkeley DB ${BDB_VERSION_ZIP}.zip..."
    http_get "${BDB_URL_ZIP}" "${BDB_VERSION_ZIP}.zip" "${BDB_HASH_ZIP}"

    # Check for unzip
    if ! check_exists unzip; then
        print_error "unzip not found. Please install it or use USE_ZIP=false for tar.gz"
        exit 1
    fi

    print_status "Extracting ZIP archive..."
    unzip -q "${BDB_VERSION_ZIP}.zip" -d "$BDB_PREFIX"
    cd "${BDB_PREFIX}/${BDB_VERSION_ZIP}/"
else
    print_status "Downloading Berkeley DB ${BDB_VERSION}.tar.gz..."
    http_get "${BDB_URL}" "${BDB_VERSION}.tar.gz" "${BDB_HASH}"

    print_status "Extracting TAR.GZ archive..."
    tar -xzf ${BDB_VERSION}.tar.gz -C "$BDB_PREFIX"
    cd "${BDB_PREFIX}/${BDB_VERSION}/"
fi

# Apply comprehensive C++11 compatibility patches
print_status "Applying C++11 compatibility patches..."

# The same names are used by compiler builtins and by the C11 atomics.
print_status "Renaming atomic_compare_exchange and atomic_init..."
sed -i.old 's/atomic_compare_exchange/atomic_compare_exchange_db/g' dbinc/atomic.h dbinc/mutex_int.h mutex/mut_method.c mutex/mut_win32.c mutex/mut_tas.c
sed -i.old2 's/atomic_init/atomic_init_db/g' dbinc/atomic.h mp/mp_fget.c mp/mp_mvcc.c mp/mp_region.c mutex/mut_method.c mutex/mut_tas.c

# Update config.guess and config.sub
# The packaged copies are from 2009 and fail on newer systems. Use one pinned version from
# https://git.savannah.gnu.org/cgit/config.git and refuse anything that does not match its hash.
print_status "Updating config.guess and config.sub for modern systems..."

CONFIG_COMMIT='55eaf3e779455c4e5cc9f82efb5278be8f8f900b'
CONFIG_GUESS_HASH='2d1ff7bca773d2ec3c6217118129220fa72d8adda67c7d2bf79994b3129232c1'
CONFIG_SUB_HASH='3a4befde9bcdf0fdb2763fc1bfa74e8696df94e1ad7aac8042d133c8ff1d2e32'

# Args: <file name> <sha256_hash>
# The GNU web server is often slow or down, so the second source is the GNU git server.
fetch_config_file() {
    local name="$1" hash="$2" tmp="dist/$1.tmp" repo="dist/config-git" source
    local url="https://git.savannah.gnu.org/cgit/config.git/plain/${name}?id=${CONFIG_COMMIT}"
    for source in web git web; do
        rm -f "${tmp}"
        if [ "${source}" = git ]; then
            if check_exists git; then
                [ -d "${repo}" ] || git clone -q --bare https://https.git.savannah.gnu.org/git/config.git "${repo}" || true
                git --git-dir="${repo}" show "${CONFIG_COMMIT}:${name}" > "${tmp}" 2>/dev/null || true
            fi
        elif check_exists curl; then
            curl -fsSL --max-time 30 "${url}" -o "${tmp}" 2>/dev/null || true
        else
            wget -q --tries=1 --timeout=30 "${url}" -O "${tmp}" 2>/dev/null || true
        fi
        if [ -s "${tmp}" ] && sha256_check "${hash}" "${tmp}" >/dev/null 2>&1; then
            mv "${tmp}" "dist/${name}"
            chmod +x "dist/${name}"
            print_status "Verified ${name}"
            return 0
        fi
    done
    rm -f "${tmp}"
    print_error "Could not download a verified ${name}" >&2
    return 1
}

fetch_config_file config.guess "${CONFIG_GUESS_HASH}" || exit 1
fetch_config_file config.sub "${CONFIG_SUB_HASH}" || exit 1

# Configure and build
print_status "Configuring Berkeley DB..."
cd build_unix/

# Determine the correct source path based on which format we used
if [ "${USE_ZIP}" = "true" ]; then
    SOURCE_PATH="${BDB_PREFIX}/${BDB_VERSION_ZIP}"
else
    SOURCE_PATH="${BDB_PREFIX}/${BDB_VERSION}"
fi

# Name the mutex implementation: the configure test programs do not compile with current compilers, and
# the fcntl fallback crashes the GUI on Ubuntu 25 and later. The -Wno-error flags let the rest of the
# configure tests (C89) compile with GCC 14 and later.
CFLAGS="${CFLAGS:--O2} -std=gnu17 -Wno-error=implicit-function-declaration -Wno-error=implicit-int" \
"${SOURCE_PATH}/dist/configure" \
  --enable-cxx --disable-shared --disable-replication --with-pic \
  --prefix="${BDB_PREFIX}" \
  --with-mutex=POSIX/pthreads \
  "${@}"

print_status "Building Berkeley DB (this may take a while)..."
make -j"$(nproc 2>/dev/null || getconf _NPROCESSORS_ONLN)"

print_status "Installing Berkeley DB..."
make install

# Display completion message
echo
print_status "Berkeley DB 4.8.30 build complete!"
echo
echo -e "Installation prefix: ${GREEN}${BDB_PREFIX}${NC}"
echo
echo "When compiling X Coin, configure with:"
echo
echo "  export BDB_PREFIX='${BDB_PREFIX}'"
echo '  ./configure BDB_LIBS="-L${BDB_PREFIX}/lib -ldb_cxx-4.8" BDB_CFLAGS="-I${BDB_PREFIX}/include" ...'
echo
echo "Or directly:"
echo "  ./configure BDB_LIBS=\"-L${BDB_PREFIX}/lib -ldb_cxx-4.8\" BDB_CFLAGS=\"-I${BDB_PREFIX}/include\" ..."
echo

# Optional: Create a config file for easy sourcing
CONFIG_FILE="${BDB_PREFIX}/db4-config.sh"
cat > "${CONFIG_FILE}" << EOF
# Berkeley DB 4.8.30 Configuration
# Source this file before building your cryptocurrency node
# Usage: source ${CONFIG_FILE}

export BDB_PREFIX='${BDB_PREFIX}'
export BDB_LIBS="-L\${BDB_PREFIX}/lib -ldb_cxx-4.8"
export BDB_CFLAGS="-I\${BDB_PREFIX}/include"

echo "Berkeley DB 4.8.30 environment configured:"
echo "  BDB_PREFIX: \${BDB_PREFIX}"
echo "  BDB_LIBS: \${BDB_LIBS}"
echo "  BDB_CFLAGS: \${BDB_CFLAGS}"
EOF

print_status "Configuration saved to: ${CONFIG_FILE}"
echo -e "You can source this file before building: ${GREEN}source ${CONFIG_FILE}${NC}"
echo
echo -e "${RED}(㇏(•̀ᵥᵥ•́)ノ)${PURPLE} This shit ain't nothin' to me man!${NC}"
echo
