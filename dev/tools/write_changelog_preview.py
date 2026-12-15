"""Explicit development-only creation of the requested release-note preview."""
from pathlib import Path


def main():
    target = Path(__file__).resolve().parents[2] / 'ui_runtime/config/ChangeLog.md'
    if target.exists():
        raise SystemExit('Refusing to overwrite the user-maintained changelog')
    text = (
        '# \u66f4\u65b0\u65e5\u5fd7\n\n'
        '## v0.2 (2026-10-19)\n'
        '- **\u4e3b\u8981**\n'
        '  - \u539f\u751f C++ / Qt Widgets \u65e0\u8fb9\u6846\u7a97\u53e3\u6a21\u677f\n'
        '    - \u516c\u5171\u63a7\u4ef6\u7edf\u4e00\u7ba1\u7406\u4e3b\u9898\u3001\u95f4\u8ddd\u548c DPI\n'
        '      - \u7b2c\u56db\u5c42\u793a\u4f8b\uff1a\u68c0\u67e5\u7f29\u8fdb\u3001\u6362\u884c\u548c\u9879\u76ee\u7ed3\u675f\u540e\u7684\u95f4\u8ddd\n'
        '    - \u540c\u7ec4\u7b2c\u4e09\u5c42\u6761\u76ee\uff0c\u7528\u4e8e\u5bf9\u6bd4\u884c\u8ddd\n'
        '  - \u4fa7\u680f\u652f\u6301\u62d6\u62fd\u5c55\u5f00\u3001\u6298\u53e0\u548c\u8c03\u6574\u5bbd\u5ea6\n'
        '  - \u5173\u4e8e\u9875\u81ea\u52a8\u8bfb\u53d6 `ui_runtime/config/ChangeLog.md`\n'
        '- **\u6392\u7248\u6548\u679c\u793a\u4f8b**\n'
        '  - **\u52a0\u7c97\u6587\u5b57**\u4e0e `inline code` \u6df7\u6392\n'
        '  - \u8fd9\u662f\u4e00\u6761\u8f83\u957f\u7684\u65e0\u5e8f\u5217\u8868\u8bf4\u660e\uff0c\u7f29\u7a84\u7a97\u53e3\u540e\u53ef\u4ee5\u68c0\u67e5\u81ea\u52a8\u6362\u884c\uff1b\u7eed\u884c\u5e94\u4e0e\u6b63\u6587\u5bf9\u9f50\uff0c\u4e0d\u5e94\u56de\u5230\u5706\u70b9\u7684\u4f4d\u7f6e\u3002\n\n'
        '\u666e\u901a\u6bb5\u843d\uff1a\u8fd9\u4efd\u65e5\u5fd7\u540c\u65f6\u7528\u4e8e\u67e5\u770b\u7248\u672c\u6298\u53e0\u3001\u56db\u5c42\u7f29\u8fdb\u548c\u660e\u6697\u4e3b\u9898\u4e0b\u7684\u6587\u672c\u6548\u679c\u3002\n\n'
        '### \u8868\u683c\u793a\u4f8b\n\n'
        '| \u7c7b\u578b | \u68c0\u67e5\u5185\u5bb9 |\n'
        '| --- | --- |\n'
        '| \u5217\u8868 | \u56db\u5c42\u7f29\u8fdb\u3001\u6362\u884c\u3001\u7ec4\u95f4\u8ddd |\n'
        '| \u683c\u5f0f | **\u52a0\u7c97**\u3001`code`\u3001\u6807\u9898 |\n\n'
        '```diff\n- old value\n+ new value\n```\n\n'
        '## v0.1 (2026-10-18)\n'
        '- **\u521d\u59cb\u6a21\u677f**\n'
        '  - \u7a97\u53e3\u3001\u6807\u9898\u680f\u548c\u5bfc\u822a\u6846\u67b6\n'
        '  - \u4e3b\u9875\u5217\u8868\u4e0e\u8bbe\u7f6e\u9875\u793a\u4f8b\n'
    )
    target.write_text(text, encoding='utf-8')


if __name__ == '__main__':
    main()
