// TFTD-сценарий -> UFO-вариант: прицел отладочного боя (176,96) -> (128,72), адреса D1/D2 -> от *scr_battle$pf_page,
// снимки — в каталог _ufo. node tools/ufo_variant.js имя [доп. строки после poke 4E:39A3]
const fs = require('fs');
const [name, extra] = process.argv.slice(2);
let s = fs.readFileSync(`tests/${name}.oxs`, 'utf8');
s = s.replace(/ D1:([0-9A-F]{4})/g, (m, h) => ' *scr_battle$pf_page:' + (0x4000 + parseInt(h, 16)).toString(16).toUpperCase())
     .replace(/ D2:([0-9A-F]{4})/g, (m, h) => ' *scr_battle$pf_page:' + (0x8000 + parseInt(h, 16)).toString(16).toUpperCase());
s = s.split(`tmp/shots/${name}/`).join(`tmp/shots/${name}_ufo/`);
s = s.replace(/^pokew _cursor_x 176$/mg, 'pokew _cursor_x 128').replace(/^pokew _cursor_y 96$/mg, 'pokew _cursor_y 72');
if (extra) s = s.replace(/^(poke 4E:39A3 \d+)$/m, '$1\n' + extra.replace(/;/g, '\n'));
fs.writeFileSync(`tests/${name}_ufo.oxs`, s);
