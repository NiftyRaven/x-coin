package=native_cctools
ifeq ($(host_arch),aarch64)
$(package)_version=2ef2e931cf641547eb8a68cfebde61003587c9fd
else
$(package)_version=55562e4073dea0fbfd0b20e0bf69ffe6390c7f97
endif
$(package)_download_path=https://github.com/tpoechtrager/cctools-port/archive
$(package)_file_name=$($(package)_version).tar.gz
ifeq ($(host_arch),aarch64)
$(package)_sha256_hash=6b73269efdf5c58a070e7357b66ee760501388549d6a12b423723f45888b074b
else
$(package)_sha256_hash=e51995a843533a3dac155dd0c71362dd471597a2d23f13dff194c6285362f875
endif
$(package)_build_subdir=cctools
ifneq ($(host_arch),aarch64)
$(package)_patches=ld64_disable_threading.patch
endif
$(package)_dependencies=native_libtapi

define $(package)_set_vars
  $(package)_config_opts=--target=$(host)
  $(package)_ldflags+=-Wl,-rpath=\\$$$$$$$$\$$$$$$$$ORIGIN/../lib
  ifeq ($(strip $(FORCE_USE_SYSTEM_CLANG)),)
  $(package)_config_opts+=--enable-lto-support --with-llvm-config=$(build_prefix)/bin/llvm-config
  endif
  $(package)_cc=$(clang_prog)
  $(package)_cxx=$(clangxx_prog)
endef

ifneq ($(host_arch),aarch64)
define $(package)_preprocess_cmds
  patch -p1 < $($(package)_patch_dir)/ld64_disable_threading.patch
endef
endif

define $(package)_config_cmds
  $($(package)_autoconf)
endef

define $(package)_build_cmds
  $(MAKE)
endef

define $(package)_stage_cmds
  $(MAKE) DESTDIR=$($(package)_staging_dir) install
endef

define $(package)_postprocess_cmds
  rm -rf share
endef
