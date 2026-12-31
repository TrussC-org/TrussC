// Keep the public coordinate contract consistent in every supported language.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const TOML = require('smol-toml');
const prose = TOML.parse(fs.readFileSync(process.argv[2] || path.join(__dirname, '../../reference/api-reference.toml'), 'utf8'));
for (const lang of ['en', 'ja', 'ko']) {
    for (const id of ['Node::getMouseX', 'Node::getMouseY', 'Node::getPMouseX', 'Node::getPMouseY', 'MouseEventArgs::pos']) {
        const text = prose[id].details[lang];
        for (const term of ['z = 0', 'LayerNode/ViewportNode', 'globalToLocal(Vec3(screenX, screenY, 0))']) {
            assert.ok(text.includes(term), `${id} (${lang}) must document ${term}`);
        }
    }
    assert.ok(prose['MouseMoveEventArgs::delta'].details[lang].includes('MouseEventArgs::pos'), `delta (${lang}) must share the receiver-plane convention`);
}
console.log('Mouse receiver-plane reference contract passes in en/ja/ko');
