# ---------------------------------------------------------------------------
# lwIP (third_party/lwip, unmodified) for both kernels.  Its configuration is
# src64/netport/lwipopts.h; kernel/net64.c drives it.  The sources are built for
# size: the kernel image has a fixed budget.
# ---------------------------------------------------------------------------
LWIP_DIR = third_party/lwip/src
LWIP_NAMES = core/def core/inet_chksum core/init core/ip core/mem core/memp \
	core/netif core/pbuf core/stats core/tcp core/tcp_in core/tcp_out core/timeouts core/udp \
	core/ipv4/dhcp core/ipv4/etharp core/ipv4/icmp core/ipv4/ip4 \
	core/ipv4/ip4_addr core/ipv4/ip4_frag netif/ethernet
LWIP_INCLUDES = -I$(SRC64_DIR)/netport -I$(SRC64_DIR)/mpport/libc \
	-isystem $(LWIP_DIR)/include
LWIP_OBJS = $(LWIP_NAMES:%=$(BUILD64_DIR)/lwip/%.o)
A64_LWIP_OBJS = $(LWIP_NAMES:%=$(BUILD64_DIR)/aarch64/lwip/%.o)

# First-party files that include lwIP headers.
LWIP_USERS = net64 socket_inet64
$(LWIP_USERS:%=$(BUILD64_DIR)/kernel/%.o) : X64_CFLAGS += $(LWIP_INCLUDES)
$(LWIP_USERS:%=$(BUILD64_DIR)/aarch64/kernel/%.o) : A64_CFLAGS += $(LWIP_INCLUDES)

# Reached through system headers, which -MMD leaves out.
$(LWIP_OBJS) $(A64_LWIP_OBJS) $(LWIP_USERS:%=$(BUILD64_DIR)/kernel/%.o) \
	$(LWIP_USERS:%=$(BUILD64_DIR)/aarch64/kernel/%.o) : \
	$(SRC64_DIR)/netport/lwipopts.h $(SRC64_DIR)/netport/arch/cc.h

$(BUILD64_DIR)/lwip/%.o : $(LWIP_DIR)/%.c
	@$(MKDIR) $(dir $@)
	$(X64_CC) $(X64_BASE_CFLAGS) $(VENDOR64_WARNINGS) $(LWIP_INCLUDES) -Os \
		$(X64_DEPFLAGS) -c $< -o $@

$(BUILD64_DIR)/aarch64/lwip/%.o : $(LWIP_DIR)/%.c
	@$(MKDIR) $(dir $@)
	$(A64_CC) $(A64_BASE_CFLAGS) $(VENDOR64_WARNINGS) $(LWIP_INCLUDES) -Os -c $< -o $@
