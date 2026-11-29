#!/usr/bin/env python3
"""Test the real storage modules without starting PDF rendering or native windows."""
from native_test import run_native

run_native('test-storage.cpp', objects=['persistent_file.o', 'workspace_state.o',
    'workspace_store.o', 'session_store.o'], arguments=[])
