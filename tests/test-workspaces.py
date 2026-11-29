#!/usr/bin/env python3
"""Test named workspace restoration with native windows and isolated storage."""
from native_test import run_native

run_native("test-workspaces.cpp", timeout=120)
