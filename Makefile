SHELL := /usr/bin/env bash
VERSION := $(shell tr -d '[:space:]' < VERSION)
ARCH := amd64

.PHONY: all debs kernel iso test-iso lint clean docker-build help

help:
	@echo "FlyOS $(VERSION) — alvos:"
	@echo "  make debs         Pacotes .deb em dist/debs"
	@echo "  make kernel       Fly Kernel em dist/kernel (longo)"
	@echo "  make iso          ISO em dist/ (requer kernel + debs)"
	@echo "  make all          Build completo em container Debian 12"
	@echo "  make test-iso     Smoke test QEMU da ISO"
	@echo "  make lint         shellcheck + validação"
	@echo "  make clean        Remove work/ e dist/"

debs:
	bash ./packages/build-debs.sh

kernel:
	bash ./kernel/build.sh

iso:
	sudo bash ./iso/build-iso.sh

test-iso:
	bash ./scripts/test-iso.sh

lint:
	bash ./scripts/lint.sh

docker-build:
	bash ./scripts/docker-build.sh

all: docker-build

clean:
	rm -rf work dist
