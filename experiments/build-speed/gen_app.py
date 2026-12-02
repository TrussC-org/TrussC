"""Create a disposable synthetic app through the real trusscli project generator."""
import argparse
import json
from pathlib import Path
import shutil
from common import positive, require_shader_compiler, run


def generate(trusscli, tc_root, out, classes):
    require_shader_compiler(tc_root.resolve())
    out = out.resolve()
    if out.exists():
        raise ValueError(f'Output must not exist: {out}')
    run([trusscli, 'new', out, '--tc-root', tc_root.resolve(), '--ide', 'cmake'])
    src = out / 'src'
    shutil.rmtree(src)
    src.mkdir()
    (src / 'Shared.h').write_text('#pragma once\nstruct Shared { float step = 0.01f; };\n', encoding='utf-8')
    for i in range(classes):
        shared = i < 3
        (src / f'Widget{i}.h').write_text('''#pragma once
#include <TrussC.h>
''' + ('#include "Shared.h"\n' if shared else '') + f'''
class Widget{i} : public tc::Node {{
public:
    void setup() override;
    void update() override;
    void draw() override;
private:
    tc::Vec2 position_{{10.0f, 20.0f}};
    tc::Color color_{{0.2f, 0.5f, 0.8f}};
    float radius_ = 4.0f;
    int presses_ = 0;
    tc::EventListener listener_;
''' + ('    Shared shared_;\n' if shared else '') + '};\n', encoding='utf-8')
        (src / f'Widget{i}.cpp').write_text(f'''#include <TrussC.h>
#include "Widget{i}.h"

void Widget{i}::setup() {{
    listener_ = tc::events().keyPressed.listen([this](tc::KeyEventArgs&) {{ ++presses_; }});
}}
void Widget{i}::update() {{
    position_.x += ''' + ('shared_.step' if shared else '0.01f') + f''';
}}
void Widget{i}::draw() {{
    tc::setColor(color_);
    tc::drawCircle(position_.x, position_.y, radius_);
}}
''', encoding='utf-8')
    includes = ''.join(f'#include "Widget{i}.h"\n' for i in range(classes))
    members = ''.join(f'    std::shared_ptr<Widget{i}> widget{i}_;\n' for i in range(classes))
    setup = ''.join(f'    widget{i}_ = std::make_shared<Widget{i}>();\n    addChild(widget{i}_);\n' for i in range(classes))
    (src / 'tcApp.h').write_text('#pragma once\n#include <TrussC.h>\n' + includes + '''
class tcApp : public tc::App {
public:
    void setup() override;
    void draw() override;
private:
''' + members + '};\n', encoding='utf-8')
    (src / 'tcApp.cpp').write_text('#include "tcApp.h"\nvoid tcApp::setup() {\n' + setup +
                                    '}\nvoid tcApp::draw() { tc::clear(0.12f); }\n', encoding='utf-8')
    (src / 'main.cpp').write_text('''#include "tcApp.h"
int main() {
    tc::WindowSettings settings;
    settings.setSize(640, 480);
    return TC_RUN_APP(tcApp, settings);
}
''', encoding='utf-8')
    (out / 'build-speed.json').write_text(json.dumps({'classes': classes, 'tc_root': str(tc_root.resolve())}), encoding='utf-8')
    return out


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--classes', type=positive, default=30)
    p.add_argument('--trusscli', type=Path, required=True)
    p.add_argument('--tc-root', type=Path, required=True)
    p.add_argument('out_dir', type=Path)
    a = p.parse_args()
    print(generate(a.trusscli.resolve(), a.tc_root, a.out_dir, a.classes))
