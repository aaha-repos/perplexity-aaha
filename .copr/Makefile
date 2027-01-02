# SPDX-License-Identifier: Apache-2.0
# COPR SCM method "make srpm". Run in the repository root on a reviewed commit.
SHELL := /usr/bin/bash
export outdir
.PHONY: srpm
srpm:
	@set -euo pipefail; \
	test -n "$${outdir:-}" && test -d "$$outdir" || { echo "Specify an existing outdir" >&2; exit 2; }; \
	work=$$(mktemp -d); trap 'rm -r -- "$$work"' EXIT; \
	bash qt/packaging/build-preview.sh --srpm-only "$$work/source"; \
	install -m 0644 "$$work/source/"*.src.rpm "$$outdir/"
