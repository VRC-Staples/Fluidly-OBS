// Install the native wallpaper input before Fluidly chooses a browser or host.
(() => {
  const bands = new Float32Array(128);
  let gain = 1, meter, clearMeter, previous;
  const bars = [];
  function setMeter(visible) {
    if (!visible && !meter) return;
    if (!meter) {
      meter = document.createElement('aside');
      meter.style.cssText = 'position:absolute;top:5%;right:4%;padding:18px 24px;background:#071020df;color:white;border-radius:12px;display:grid;grid-template-columns:auto 240px;gap:8px 18px;align-items:center;font:600 22px Segoe UI';
      for (const [name,color] of [['Bass','#69f3de'],['Mid','#87bbff'],['Treble','#e9a3ff']]) {
        const label = document.createElement('span'), bar = document.createElement('i');
        label.textContent = name;
        bar.style.cssText = `background:${color};height:12px;transform:scaleX(0);transform-origin:left;transition:transform 65ms linear`;
        bars.push(bar);
        meter.append(label,bar);
      }
      document.body.append(meter);
    }
    meter.hidden = !visible;
    meter.style.display = visible ? 'grid' : 'none';
  }
  function update(options) {
    if (!window.fluidReady) return;
    gain = options.inputGain / 100;
    setMeter(options.showMeter);
    const duration = previous && ['preset','palette','physics','lighting'].some(key=>previous[key]!==options[key]) ? options.transition : 0;
    for (const key of hostOrder) {
      const p = properties[key];
      let value = options[key];
      if (value === undefined) continue;
      if (p.type === 'color') value = [value & 255,(value >>> 8) & 255,(value >>> 16) & 255].map(x=>x/255).join(' ');
      value = validated(p, value);
      if (value === null || p.value === value) continue;
      // OBS expands preset selections into their sliders. Apply every actual difference,
      // including a manual return to factory values within a non-default look.
      if (['preset','palette','physics','lighting','reaction','profile','transition'].includes(key)) change(key,value,duration);
      else setValue(key,value,duration);
    }
    previous = options;
  }
  window.addEventListener('fluidlySettings', event => update(event.detail));
  window.wallpaperRegisterAudioListener = receive => {
    window.addEventListener('fluidlySpectrum', ({detail}) => {
      if (document.hidden || !window.fluidReady || detail?.bands?.length !== 128) return;
      for (let i=0; i<128; i++) bands[i] = Math.min(1, detail.bands[i] * gain / 1000);
      receive(bands);
      if (!meter || meter.hidden) return;
      let start = 0;
      ranges.forEach(({end},index) => {
        let sum = 0;
        for (let i=start; i<end; i++) sum += bands[i]**2 + bands[64+i]**2;
        bars[index].style.transform = `scaleX(${Math.min(1, 3*Math.sqrt(sum/(2*(end-start))))})`;
        start = end;
      });
      clearTimeout(clearMeter);
      clearMeter = setTimeout(()=>bars.forEach(bar=>bar.style.transform='scaleX(0)'),250);
    });
  };
})();
