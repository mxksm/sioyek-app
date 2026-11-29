#!/usr/bin/env python3
"""Selected note movement through native mouse events, with persisted geometry."""
from native_test import run_native
run_native('test-note-drag.cpp', timeout=60)
