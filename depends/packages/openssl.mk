openssl_version := 3.0.15
openssl_file    := openssl-$(openssl_version).tar.gz
openssl_url     := https://github.com/openssl/openssl/releases/download/openssl-$(openssl_version)/$(openssl_file)
openssl_sha256  := 23c666d0edf20f14249b3d8f0368acaee9ab585b09e1de82107c66e1f3ec9533

ifeq ($(HOST),aarch64-linux-android)
openssl_env := PATH=$(NDK_BIN):$$PATH ANDROID_NDK_ROOT=$(ANDROID_NDK_ROOT)
openssl_configure := $(openssl_env) ./Configure android-arm64 \
	      -D__ANDROID_API__=$(ANDROID_API) no-shared no-tests no-dso no-engine no-sock \
	      --prefix=$(PREFIX) --openssldir=$(PREFIX)/ssl --libdir=lib
else
openssl_env :=
openssl_configure := CC=gcc-posix ./Configure mingw64 no-shared no-tests no-dso no-engine no-sock \
	      --prefix=$(PREFIX) --openssldir=$(PREFIX)/ssl --libdir=lib \
	      --cross-compile-prefix=$(HOST)-
endif

openssl: | $(WORK) $(PREFIX)
	$(call fetch,$(openssl_url),$(openssl_file),$(openssl_sha256))
	@if [ ! -f $(PREFIX)/.stamp_openssl ]; then \
	  echo "Building OpenSSL $(openssl_version) for $(HOST)"; \
	  rm -rf $(WORK)/openssl-$(openssl_version); \
	  tar xzf $(SOURCES)/$(openssl_file) -C $(WORK); \
	  cd $(WORK)/openssl-$(openssl_version) && \
	  $(openssl_configure) && \
	  $(openssl_env) $(MAKE) build_libs && \
	  $(openssl_env) $(MAKE) install_dev && \
	  touch $(PREFIX)/.stamp_openssl; \
	else \
	  echo "OpenSSL already built"; \
	fi
