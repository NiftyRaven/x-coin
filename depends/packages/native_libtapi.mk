package=native_libtapi
ifeq ($(host_arch),aarch64)
$(package)_version=664b8414f89612f2dfd35a9b679c345aa5389026
$(package)_sha256_hash=62e419c12d1c9fad67cc1cd523132bc00db050998337c734c15bc8d73cc02b61
else
$(package)_version=3efb201881e7a76a21e0554906cf306432539cef
$(package)_sha256_hash=380c1ca37cfa04a8699d0887a8d3ee1ad27f3d08baba78887c73b09485c0fbd3
endif
$(package)_download_path=https://github.com/tpoechtrager/apple-libtapi/archive
$(package)_download_file=$($(package)_version).tar.gz
$(package)_file_name=$($(package)_version).tar.gz

ifeq ($(strip $(FORCE_USE_SYSTEM_CLANG)),)
$(package)_dependencies=native_clang
endif

define $(package)_build_cmds
  CMAKE_POLICY_VERSION_MINIMUM=3.5 CXXFLAGS="-include cstdint -include limits" CC=$(clang_prog) CXX=$(clangxx_prog) INSTALLPREFIX=$($(package)_staging_prefix_dir) ./build.sh
endef

define $(package)_stage_cmds
  ./install.sh && \
  mkdir -p $($(package)_staging_prefix_dir)/include/llvm-c && \
  cp src/llvm/include/llvm-c/lto.h $($(package)_staging_prefix_dir)/include/llvm-c
endef
