// Development-only oracle. Neither this file nor the JS reference is packaged.
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const root = path.resolve(__dirname, '../tests/reference');
const context = vm.createContext({});
vm.runInContext(fs.readFileSync(path.join(root, 'changelog_markdown.js'), 'utf8'), context);
const samples = [
  '',
  '# Title\n## v1 (2026-10-19)\n- **Parent**\n  - child\n    - grandchild\n      - leaf\n  - sibling\n- next\n\n## v0\nold',
  '# Heading\n## Heading 2\n### Heading 3\n###### Heading 6\nplain <tag> & **bold** and `code`',
  '| Name | Value |\n| :--- | ---: |\n| **one** | `two` |\n| three | <four> |\nend',
  '```diff\n-old\n+new\n same\n\n```\n```cpp\n<a>&b\n```',
  '- parent\n\n\t- tab child\n        - deep\n  - child parent\n    + child\n  * sibling\nparagraph\n- last',
  'preamble\r\n## first  \r\n body  \r\n## \r\nignored\r\n## second\r\nend',
  '- parent\n  - middle\n    - leaf\n  - next\n    - leaf\n- other\n  - leaf'
];
const result = [];
for (const source of samples) {
  for (const scale of [1, 1.1, 1.375, 1.65]) {
    context.source = source;
    context.scale = scale;
    result.push({source, scale,
      html: vm.runInContext('toHtml(source,14,1.12,1.18,scale)', context),
      sections: vm.runInContext('parseSections(source)', context)});
  }
}
const output = JSON.stringify(result, null, 2) + '\n';
const target = path.join(root, 'changelog_goldens.json');
if (process.argv.includes('--check')) {
  if (fs.readFileSync(target, 'utf8') !== output) throw Error('Golden output drifted');
} else fs.writeFileSync(target, output, 'utf8');
