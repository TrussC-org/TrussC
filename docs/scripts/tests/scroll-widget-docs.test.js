// Guard the localized event-delivery contract alongside scrollWidgetEvents.
const assert = require('node:assert/strict');
const { test } = require('node:test');
const fs = require('node:fs');
const path = require('node:path');
const TOML = require('smol-toml');
const prose = TOML.parse(fs.readFileSync(path.join(__dirname, '../../reference/api-reference.toml'), 'utf8'));

const locales = {
    en: { order: /first/, policy: /observational/, obsolete: /do(?:es)? not (?:call|notify)/ },
    ja: { order: /最初に/, policy: /観測用/, obsolete: /呼び出さないため/ },
    ko: { order: /먼저/, policy: /관찰용/, obsolete: /호출하지 않으므로/ },
};
for (const [locale, contract] of Object.entries(locales)) {
    for (const id of ['ScrollContainer::onMouseScroll', 'ScrollBar::onMousePress']) {
        test(`${id} ${locale} documents forwarding before widget processing`, () => {
            const text = prose[id].details[locale];
            assert.match(text, contract.order);
            assert.match(text, contract.policy);
            assert.doesNotMatch(text, contract.obsolete);
            if (id.startsWith('ScrollContainer')) {
                assert.match(text, /mouseScrolled/);
                assert.match(text, /onMouseScroll\(Vec2, Vec2\)/);
            } else {
                for (const event of ['mousePressed', 'mouseReleased', 'mouseDragged'])
                    assert.ok(text.includes(event), `${event} must be documented`);
                assert.match(text, /`false`/); // Superseded continuation result.
            }
        });
    }
}
