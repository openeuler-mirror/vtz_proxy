TARGET_APP := vtz_proxy

all: $(TARGET_APP)

install: 
	mkdir -p /var/vtz/
	cp -f ../../utils/tee-monitor/vtz_proxy.conf /var/vtz/
	[ -d "/usr/bin" ] && cp -f $(TARGET_APP) /usr/bin
	[ -d "/usr/lib/systemd/system/" ] && cp -f $(TARGET_APP).service /usr/lib/systemd/system
	systemctl daemon-reload || true

APP_CFLAGS += -DSECURITY_AUTH_ENHANCE
APP_CFLAGS += -Iinclude -Iinclude/cloud
APP_CFLAGS += -Werror -Wall -Wextra -fstack-protector-all -Wl,-z,relro,-z,now,-z,noexecstack -s -fPIE -pie -D_FORTIFY_SOURCE=2 -O2
APP_LDFLAGS += -lboundscheck -Llibboundscheck/lib -lpthread

APP_SOURCES := ./vtz_proxy.c \
				./thread_pool.c \
				./virt.c \
				./serial_port.c \
				./vm.c \
				./debug.c \
				./agent.c \
				./process_data.c \
				./tlogcat.c \
				./enhance_stability.c \
				./config.c

APP_OBJECTS := $(APP_SOURCES:.c=.o)

$(TARGET_APP): $(APP_SOURCES)
	@echo "compile vtz_proxy ..."
	@$(CC) $(APP_CFLAGS) -o $@ $(APP_SOURCES) $(APP_LDFLAGS)
	@echo "compile vtz_proxy done"

clean:
	@cd $(LIBC_SEC) && $(MAKE) clean
	@rm -rf vtz_proxy

