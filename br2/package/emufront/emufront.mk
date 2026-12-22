EMUFRONT_VERSION = 0.1
EMUFRONT_SITE = $(BR2_EXTERNAL_EMUDISTRO_PATH)/../frontend
EMUFRONT_SITE_METHOD = local
EMUFRONT_DEPENDENCIES = host-pkgconf sdl2 sdl2_ttf

define EMUFRONT_BUILD_CMDS
	$(MAKE) $(TARGET_CONFIGURE_OPTS) \
		CFLAGS="$(TARGET_CFLAGS) `$(PKG_CONFIG_HOST_BINARY) --cflags sdl2 SDL2_ttf`" \
		LIBS="`$(PKG_CONFIG_HOST_BINARY) --libs sdl2 SDL2_ttf`" -C $(@D)
endef
define EMUFRONT_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/emufront $(TARGET_DIR)/usr/bin/emufront
endef

$(eval $(generic-package))
