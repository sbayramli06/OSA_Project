.PHONY: all v1 v2 v3 clean test

all: v1 v2 v3

v1:
	$(MAKE) -C v1

v2:
	$(MAKE) -C v2

v3:
	$(MAKE) -C v3

clean:
	$(MAKE) -C v1 clean
	$(MAKE) -C v2 clean
	$(MAKE) -C v3 clean

test: all
	bash tests/test_v1.sh
	bash tests/test_v2.sh
	bash tests/test_v3.sh
