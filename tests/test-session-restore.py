#!/usr/bin/env python3
"""Test the window session restoration with native application objects and isolated storage."""
from native_test import run_native

run_native("test-session-restore.cpp", timeout=120)
