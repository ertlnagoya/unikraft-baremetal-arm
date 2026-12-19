#!/usr/bin/env bash
# build.sh — build vzboot and ad-hoc sign it (with the Virtualization.framework entitlement)
set -eu
cd "$(dirname "$0")"
mkdir -p bin
swiftc -O -o bin/vzboot vzboot.swift
codesign --force --sign - --entitlements vzboot.entitlements bin/vzboot
ls -l bin/vzboot
