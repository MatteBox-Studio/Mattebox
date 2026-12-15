"""Fail closed before acceptance can consume the user's desktop input."""
import os


def require_interactive_desktop_authorization():
    if os.environ.get('CROUNDEDFRAME_ALLOW_INTERACTIVE_INPUT') != '1':
        raise RuntimeError(
            'Interactive desktop acceptance is disabled: it moves the system mouse '
            'and can steal focus. Use an isolated acceptance desktop. Only after '
            'explicit user authorization may the operator set '
            'CROUNDEDFRAME_ALLOW_INTERACTIVE_INPUT=1. '
            'This blocked run is not a native-input acceptance pass.')
