# The pinned clang 11 binary was built on Ubuntu 16.04 and needs libtinfo.so.5, which
# Ubuntu 24.04 and later no longer have. Debian 12's package (xz, unlike Ubuntu's zstd), hash from its Packages index.
package=native_libtinfo5
$(package)_version=6.4-4
$(package)_download_path=https://deb.debian.org/debian/pool/main/n/ncurses
$(package)_file_name=libtinfo5_$($(package)_version)_amd64.deb
$(package)_sha256_hash=dd347f794e651039e7b4c391f86c674fed7f415b3dca6b0937beb0d470f09c1a

define $(package)_extract_cmds
  mkdir -p $($(package)_extract_dir) && cd $($(package)_extract_dir) && \
  echo "$($(package)_sha256_hash)  $($(package)_source)" > .$($(package)_file_name).hash && \
  $(build_SHA256SUM) -c .$($(package)_file_name).hash && \
  ar x $($(package)_source) && \
  tar -xf data.tar.xz
endef

define $(package)_stage_cmds
  mkdir -p $($(package)_staging_prefix_dir)/lib && \
  cp -P $($(package)_extract_dir)/lib/x86_64-linux-gnu/libtinfo.so.5* $($(package)_staging_prefix_dir)/lib/
endef

define $(package)_postprocess_cmds
  cd $($(package)_staging_prefix_dir)/lib && \
  if [ ! -e libtinfo.so.5 ]; then \
    ln -sf libtinfo.so.5.* libtinfo.so.5; \
  fi
endef
