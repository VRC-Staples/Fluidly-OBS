// Install the native wallpaper input before Fluidly chooses a browser or host.
(() => {
  const bands = new Float32Array(128);
  let gain = 1, previous;
  function update(options) {
    if (!window.fluidReady) return;
    gain = options.inputGain / 100;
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
    });
  };
})();
