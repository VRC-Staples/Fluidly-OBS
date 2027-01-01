import {mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';

const local = path => new URL(path, import.meta.url);
const version = '0.9.0';
const html = readFileSync(local(`../shader/Fluidlyv${version}.html`), 'utf8');
const adapter = readFileSync(local('../shader/FluidlyHost.js'), 'utf8');
// Evaluate only the versioned, local shader's data declarations, not its browser code.
const start = html.indexOf('const themes = [');
const end = html.indexOf('const live = {};', start);
const sizes = html.match(/const profileSizes = \[.*?\];/);
if (start < 0 || end < 0 || !sizes || !html.includes('<body>')) throw Error('Unrecognized Fluidly schema');
// OBS is a native host. The standalone page alone consults the browser motion preference.
const schema = html.slice(start, end).replace("const reducedMotion = matchMedia('(prefers-reduced-motion: reduce)');", '');
const {groups, properties, themes, motions, lights, reactions, profileSizes, reactionKeys, routeGroups} = runInNewContext(
  `${schema}\n${sizes[0]}\n({groups, properties, themes, motions, lights, reactions, profileSizes, reactionKeys, routeGroups})`,
  {wallpaper: true}, {timeout: 1000});
// The browser-only diagnostics panel is hidden in host mode. OBS has its own meters.
delete properties.diagnostics;
groups['Detection & calibration'] = groups['Detection & calibration'].filter(key => key !== 'diagnostics');
const sectionNames = ['Presets', 'Audio', 'Detection & calibration', 'Choreography', 'Tempo & phrases',
  'Trails & swirl', 'Fluid motion', 'Colors', 'Lighting', 'Background', 'Performance', 'Modulation routes', ...routeGroups];
const shaderKeys = sectionNames.flatMap(name => groups[name]);
if (new Set(shaderKeys).size !== shaderKeys.length || Object.keys(properties).length !== shaderKeys.length ||
    !shaderKeys.every(key => Object.hasOwn(properties, key))) {
  throw Error('Every host setting must appear in exactly one OBS section');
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

// Preserve existing scenes, including those that never saved an explicit audio preset.
const energetic = reactions.findIndex(item => item.name === 'Energetic');
if (energetic !== 7) throw Error('Saved Energetic preset index changed');
const defaults = {...selectors.find(({key}) => key === 'reaction').values[energetic], reaction: energetic, frameLimit: 1};
const fields = {
  ...properties,
  showMeter: {type: 'bool', text: 'Show audio meters on canvas', value: false},
  inputGain: {type: 'slider', text: 'Visualizer gain (%)', min: 0, max: 400, value: 100},
};
const cpp = [`// Generated from Fluidly v${version} by BuildShader.mjs.`];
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
  const label = name === 'Tempo & phrases' ? 'Tempo and surface' : name.replace(' & ', ' and ');
  cpp.push(`    {"section${i + 1}", ${quote(label)}, section${i + 1}, ${routeGroups.includes(name)}},`);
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
// Keep Fluidly's rendering and use the adapter's OBS-specific image lifecycle.
const imageState = html.indexOf('      let imageGeneration = 0;');
const profileState = html.indexOf(`      ${sizes[0]}`, imageState);
const imageLoader = html.indexOf('      function imageStatus(text) {', profileState);
const settingValidation = html.indexOf('      function validated(p, raw) {', imageLoader);
const imageOpacity = 'config.TRANSPARENT = !!imageURL && val > 0;';
const initialBurst = 'if (!properties.reduced.value) multipleSplats(Math.floor(Math.random() * 20) + 5);';
if (imageState < 0 || profileState < 0 || imageLoader < 0 || settingValidation < 0 ||
    !html.includes(imageOpacity) || !html.includes(initialBurst)) throw Error('Unrecognized Fluidly startup or image loader');
// Wait for the saved Reduce motion setting before emitting the first burst.
const page = (html.slice(0, imageState) + html.slice(profileState, imageLoader) + html.slice(settingValidation))
  .replace(imageOpacity, 'config.TRANSPARENT = hasImage() && val > 0;')
  .replace(initialBurst, '');

mkdirSync(local('../build/'), {recursive: true});
writeFileSync(local('../build/Fluidly-OBS.html'), page.replace('<body>', () => `<body><script>${adapter}</script>`));
writeFileSync(local('../build/FluidlySettings.inc'), cpp.join('\n'));
console.log(`Generated ${shaderKeys.length} shader settings plus 2 OBS audio controls: ${themes.length} looks and palettes, ${motions.length} physics, ${lights.length} lighting, ${reactions.length} audio presets.`);
