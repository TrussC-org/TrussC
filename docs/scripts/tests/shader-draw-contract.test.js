const assert = require('node:assert/strict');
const { test } = require('node:test');
const fs = require('node:fs');
const path = require('node:path');
const TOML = require('smol-toml');

// Keep every localized public contract explicit about custom shader bindings.
// TC_SHADER_DOCS_TOML permits checking the same contract against an older sidecar.
const prose = TOML.parse(fs.readFileSync(process.env.TC_SHADER_DOCS_TOML ||
    path.resolve(__dirname, '../../reference/api-reference.toml'), 'utf8'));
for (const lang of ['en', 'ja', 'ko']) {
    test(`textured Mesh shader scope and explicit bindings are documented (${lang})`, () => {
        const details = prose['Mesh::drawNoLightingWithTexture'].details[lang];
        for (const term of ['pushShader()', 'Shader::setTexture()', 'Triangles', 'TriangleStrip', 'TriangleFan']) {
            assert.ok(details.includes(term), `missing ${term}`);
        }
    });
    test(`Texture/Image/Fbo shader bindings are documented (${lang})`, () => {
        const details = prose['Texture::draw'].details[lang];
        for (const term of ['pushShader()', 'Shader::setTexture()', 'Texture', 'Image', 'Fbo']) {
            assert.ok(details.includes(term), `missing ${term}`);
        }
    });
}
