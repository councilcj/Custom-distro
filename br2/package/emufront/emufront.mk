EMUFRONT_VERSION = 0.1
EMUFRONT_SITE = $(BR2_EXTERNAL_EMUDISTRO_PATH)/../frontend
EMUFRONT_SITE_METHOD = local
EMUFRONT_DEPENDENCIES = sdl2 sdl2_ttf

define EMUFRONT_BUILD_CMDS
	$(MAKE) $(TARGET_CONFIGURE_OPTS) LIBS="-lSDL2 -lSDL2_ttf" -C $(@D)
endef
define EMUFRONT_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/emufront $(TARGET_DIR)/usr/bin/emufront
endef

$(eval $(generic-package))
