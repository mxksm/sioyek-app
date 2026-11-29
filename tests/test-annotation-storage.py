#!/usr/bin/env python3
"""Exercise annotation and drawing persistence with failed writes and retries."""
from native_test import run_native
run_native('test-annotation-storage.cpp', timeout=45)
