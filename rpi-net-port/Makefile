UK_ROOT  ?= $(PWD)/../rpi-baremetal-port/workdir/unikraft
UK_LIBS  ?= $(PWD)/../rpi-baremetal-port/workdir/libs
UK_BUILD ?= $(PWD)/build
LIBS     := $(UK_LIBS)/musl:$(UK_LIBS)/lwip

all:
	@$(MAKE) -C $(UK_ROOT) A=$(PWD) L=$(LIBS) O=$(UK_BUILD)

$(MAKECMDGOALS):
	@$(MAKE) -C $(UK_ROOT) A=$(PWD) L=$(LIBS) O=$(UK_BUILD) $(MAKECMDGOALS)
