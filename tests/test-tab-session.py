#!/usr/bin/env python3
"""Session compatibility is exercised by the actual compiled storage codec."""
from native_test import run_native

run_native('test-storage.cpp', objects=['persistent_file.o', 'workspace_state.o',
    'workspace_store.o', 'session_store.o'], arguments=['--sessions-only'])
