#!/usr/bin/env python3
"""Test MRU tab switching with real application objects, temporary PDFs and isolated Qt data."""
from native_test import run_native

run_native("test-mru-tabs.cpp", timeout=45)
