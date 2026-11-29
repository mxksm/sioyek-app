#!/usr/bin/env python3
"""Test automatic workspace reading state without changing saved tab membership."""
from native_test import run_native

run_native("test-workspace-reading-state.cpp", timeout=120)
