const assert = require('node:assert/strict');
const { test } = require('node:test');
const fs = require('node:fs');
const path = require('node:path');
const TOML = require('smol-toml');

// Keep the committed assistant guidance consistent with the authored Sound API.
// In particular, play() can start at a remembered position.
test('committed Sound positioning guide uses the canonical descriptions', () => {
    const prose = TOML.parse(fs.readFileSync(path.join(__dirname, '../../reference/api-reference.toml'), 'utf8'));
    const lines = fs.readFileSync(path.join(__dirname, '../../guides/FOR_AI_ASSISTANT.md'), 'utf8').split('\n');
    for (const id of ['Sound::play', 'Sound::stop', 'Sound::setCurrentTime', 'Sound::setPos']) {
        const line = lines.find(line => line.includes(`${id}(`));
        assert.ok(line, `missing generated guide entry for ${id}`);
        assert.ok(line.endsWith(`// ${prose[id].description.en}`), `stale generated guide entry: ${line}`);
    }
});
