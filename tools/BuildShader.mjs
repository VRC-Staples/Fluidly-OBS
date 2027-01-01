import {mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';

const local = path => new URL(path, import.meta.url);
const html = readFileSync(local('../shader/Fluidlyv0.8.0.html'), 'utf8');
const adapter = readFileSync(local('FluidlyHost.js'), 'utf8');
// Evaluate only the versioned, local shader's data declarations, not its browser code.
const start = html.indexOf('const themes = [');
const end = html.indexOf('const live = {};', start);
const sizes = html.match(/const profileSizes = \[.*?\];/);
if (start < 0 || end < 0 || !sizes || !html.includes('<body>')) throw Error('Unrecognized Fluidly schema');
const {groups, properties, themes, motions, lights, reactions, profileSizes, reactionKeys} = runInNewContext(
  `${html.slice(start, end)}\n${sizes[0]}\n({groups, properties, themes, motions, lights, reactions, profileSizes, reactionKeys})`,
  {}, {timeout: 1000});
const sectionNames = ['Presets', 'Audio', 'Fluid motion', 'Colors', 'Lighting', 'Background', 'Performance'];
const shaderKeys = sectionNames.flatMap(name => groups[name]);
if (shaderKeys.length !== 61 || new Set(shaderKeys).size !== 61 ||
    Object.keys(properties).length !== 61 || !shaderKeys.every(key => Object.hasOwn(properties, key))) {
  throw Error('Expected all 61 Fluidly settings in their OBS sections');
}

const kinds = {bool: 'boolean', slider: 'slider', color: 'color', file: 'path', combo: 'combo'};
const quote = JSON.stringify;
function numeric(key, raw) {
  const p = fields[key];
  switch (p.type) {
    case 'bool':
      if (typeof raw === 'boolean') return Number(raw);
      break;
    case 'slider':
      if (Number.isInteger(raw) && raw >= p.min && raw <= p.max) return raw;
      break;
    case 'combo':
      if (p.options.some(option => option.value === raw)) return raw;
      break;
    case 'color': {
      const rgb = /^#[0-9a-f]{6}$/i.test(raw)
        ? raw.slice(1).match(/../g).map(n => parseInt(n, 16))
        : typeof raw === 'string' ? raw.split(' ').map(n => Math.round(255 * Number(n))) : [];
      if (rgb.length === 3 && rgb.every(n => Number.isInteger(n) && n >= 0 && n <= 255)) {
        const [r, g, b] = rgb;
        return 0xff000000 + r + g * 256 + b * 65536;
      }
      break;
    }
  }
  throw Error(`Invalid Fluidly value for ${key}: ${raw}`);
}

const [colors, motion, lighting] = [groups.Colors, groups['Fluid motion'], groups.Lighting];
const lookKeys = [...colors, ...motion, ...lighting];
const applyItems = (keys, items) => items.map(item => Object.fromEntries(keys.map(key => [
  key, item && ['customColor', 'studio'].includes(key) ? true : item?.[key] ?? properties[key].value,
])));
const selectors = [
  {key: 'preset', values: applyItems(lookKeys, [null, ...themes])},
  {key: 'palette', values: [{}, ...applyItems(colors, themes)], look: [0, colors.length]},
  {key: 'physics', values: [{}, ...applyItems(motion, motions)], look: [colors.length, motion.length]},
  {key: 'lighting', values: [{}, ...applyItems(lighting, lights)], look: [colors.length + motion.length, lighting.length]},
  {key: 'reaction', values: applyItems(reactionKeys, reactions)},
  {key: 'profile', values: profileSizes.map(s => s ? {quality: s[0], simResolution: s[1]} : {})},
];

// Keep the Lua integration's Energetic reaction and 30 FPS defaults.
const defaults = {...selectors.find(({key}) => key === 'reaction').values[7], reaction: 7, frameLimit: 1};
const fields = {
  ...properties,
  showMeter: {type: 'bool', text: 'Show bass / mid / treble meters on canvas', value: false},
  inputGain: {type: 'slider', text: 'Spotify input gain (%)', min: 0, max: 400, value: 100},
};
const cpp = ['// Generated from Fluidly v0.8.0 by BuildShader.mjs.'];
for (const [key, p] of Object.entries(fields)) {
  const label = key === 'backgroundFile' ? 'Background image' : p.text;
  const value = defaults[key] ?? p.value;
  const args = [`.key = ${quote(key)}`, `.label = ${quote(label)}`, `.kind = Kind::${kinds[p.type]}`];
  if (p.type === 'file') {
    args.push(`.path = ${quote(value)}`);
  } else {
    args.push(`.number = ${numeric(key, value)}`);
  }
  if (p.type === 'slider') args.push(`.min = ${p.min}`, `.max = ${p.max}`);
  if (p.type === 'combo') {
    cpp.push(`constexpr Option options_${key}[] = {`);
    for (const {label, value} of p.options) cpp.push(`    {${quote(label)}, ${value}},`);
    cpp.push('};');
    args.push(`.options = options_${key}`);
  }
  cpp.push(`constexpr Field field_${key}{${args.join(', ')}};`);
}

for (const [i, name] of sectionNames.entries()) {
  const keys = name === 'Audio' ? ['showMeter', 'inputGain', ...groups[name]] : groups[name];
  cpp.push(`constexpr const Field *section${i + 1}[] = {${keys.map(k => `&field_${k}`).join(', ')}};`);
}
cpp.push('constexpr Section sections[] = {');
for (const [i, name] of sectionNames.entries()) {
  cpp.push(`    {"section${i + 1}", ${quote(name)}, section${i + 1}},`);
}
cpp.push('};');

for (const {key, values} of selectors) {
  const options = fields[key].options;
  if (options.length !== values.length || options.some((option, i) => option.value !== i)) {
    throw Error(`Fluidly selector ${key} no longer matches its preset indexes`);
  }
  const rows = values.map((row, index) => {
    const entries = Object.entries(row);
    if (!entries.length) return 'Preset{}';
    const id = `values_${key}_${index}`;
    cpp.push(`constexpr Assignment ${id}[] = {`);
    for (const [field, value] of entries) cpp.push(`    {field_${field}, ${numeric(field, value)}},`);
    cpp.push('};');
    return id;
  });
  cpp.push(`constexpr Preset presets_${key}[] = {${rows.join(', ')}};`);
}
cpp.push('constexpr Selector selectors[] = {');
for (const {key, look} of selectors) {
  cpp.push(`    {field_${key}, presets_${key}${look ? `, ${look.join(', ')}` : ''}},`);
}
cpp.push('};', '');
// OBS Browser serves absolute Windows paths through its own local-file origin.
const assignment = "url = new URL(parts.map(encodeURIComponent).join('/'), location.href).href;";
const branch = html.indexOf('const parts = input.replaceAll');
const finish = html.indexOf(assignment, branch);
if (branch < 0 || finish < 0) throw Error('Unrecognized Fluidly image loader');
const page = html.slice(0, branch) + String.raw`const path = input.replaceAll('\\', '/');
          if (location.origin !== 'http://absolute' || !/^[a-z]:\/.+\.(png|jpe?g|webp)$/i.test(path)) return;
          const parts = path.slice(3).split('/');
          if (parts.some(part => !part || /[<>:"|?*\u0000-\u001f]|[. ]$/.test(part))) return;
          url = location.origin + '/' + path.slice(0, 3) + parts.map(encodeURIComponent).join('/');`
  + html.slice(finish + assignment.length);

mkdirSync(local('../build/'), {recursive: true});
writeFileSync(local('../build/Fluidly-OBS.html'), page.replace('<body>', () => `<body><script>${adapter}</script>`));
writeFileSync(local('../build/FluidlySettings.inc'), cpp.join('\n'));
console.log(`Generated ${shaderKeys.length} shader settings plus 2 OBS audio controls: ${themes.length} looks and palettes, ${motions.length} physics, ${lights.length} lighting, ${reactions.length} audio presets.`);
