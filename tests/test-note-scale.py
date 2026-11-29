#!/usr/bin/env python3
"""Scale selected and edited notes using native keyboard events."""
from native_test import run_native
run_native('test-note-scale.cpp', timeout=60)
