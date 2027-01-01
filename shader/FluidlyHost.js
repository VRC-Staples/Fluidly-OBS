// Install the native wallpaper input before Fluidly chooses a browser or host.
const {loadImage, removeImage, hasImage} = (() => {
  const bands = new Float32Array(128);
  // Match the native Spectrum analyzer's 2048-point FFT at 48 kHz. Low log
  // bands can share a bin; Fluidly needs its index for the distinct bass option.
  const edges = Uint16Array.from({length: 65}, (_, i) => Math.ceil(25 * 640 ** (i / 64) * 2048 / 48000));
  let gain = 1, previous;
  let selection, pendingImage, imageURL = '';

  function clearImage() {
    if (pendingImage) {
      const image = pendingImage;
      pendingImage = undefined;
      image.onerror();
      image.removeAttribute('src');
    }
    if (!imageURL) return;
    backdrop.style.backgroundImage = '';
    if (imageURL.startsWith('blob:')) URL.revokeObjectURL(imageURL);
    imageURL = '';
    config.TRANSPARENT = false;
    requestDraw();
  }

  function removeImage() {
    selection = undefined;
    clearImage();
  }

  async function loadImage(input) {
    clearImage();
    if (input === '') return;
    let url;
    if (typeof input === 'string') {
      // OBS Browser serves absolute Windows paths through its own local-file origin.
      const path = input.replaceAll('\\', '/');
      if (location.origin !== 'http://absolute' || !/^[a-z]:\/.+\.(png|jpe?g|webp)$/i.test(path)) return 'path';
      const parts = path.slice(3).split('/');
      if (parts.some(part => !part || /[<>:"|?*\u0000-\u001f]|[. ]$/.test(part))) return 'path';
      try {
        url = location.origin + '/' + path.slice(0, 3) + parts.map(encodeURIComponent).join('/');
      } catch {
        return 'path';
      }
    } else {
      if (!input?.size || input.size > 16 * 1024 * 1024 ||
          !['image/png', 'image/jpeg', 'image/webp'].includes(input.type)) return 'path';
      url = URL.createObjectURL(input);
    }

    const image = new Image();
    pendingImage = image;
    try {
      const ready = new Promise((resolve, reject) => {
        image.onload = resolve;
        image.onerror = reject;
      });
      image.src = url;
      await ready;
      if (pendingImage !== image) return;
      const {naturalWidth: width, naturalHeight: height} = image;
      if (width > 8192 || height > 8192 || width * height > 32000000) return 'dimensions';
      await image.decode();
      if (pendingImage !== image) return;
      backdrop.style.backgroundImage = `url("${url}")`;
      imageURL = url;
      config.TRANSPARENT = properties.backgroundOpacity.value > 0;
      requestDraw();
    } catch {
      if (pendingImage === image) return 'load';
    } finally {
      if (pendingImage === image) pendingImage = undefined;
      if (url !== imageURL && url.startsWith('blob:')) URL.revokeObjectURL(url);
    }
  }

  function updateBackground(raw) {
    const path = typeof raw === 'string' ? raw.trim() : null;
    const retry = selection?.path === path;
    if (retry && !selection.retry) return;
    const current = selection = {path, retry: false};
    loadImage(path).then(failure => {
      if (selection !== current || !failure || retry) return;
      // OBS replays settings every second. Give a load/decode failure one retry,
      // never retry a queued, successful or rejected-by-policy image on replay.
      current.retry = failure === 'load';
      const reason = failure === 'dimensions' ? 'exceeds 32 MP or 8192 pixels per side'
        : failure === 'path' ? 'must be a local PNG, JPEG or WebP'
        : 'could not be loaded';
      console.warn(`[Fluidly] Background image ${reason}. Clear the image setting before selecting it again.`);
    });
  }
  function update(options) {
    if (!window.fluidReady) return;
    gain = options.inputGain / 100;
    const duration = previous && ['preset','palette','physics','lighting'].some(key=>previous[key]!==options[key]) ? options.transition : 0;
    for (const key of hostOrder) {
      let value = options[key];
      if (value === undefined) continue;
      if (key === 'backgroundFile') {
        updateBackground(value);
        continue;
      }
      const p = properties[key];
      if (p.type === 'color') value = [value & 255,(value >>> 8) & 255,(value >>> 16) & 255].map(x=>x/255).join(' ');
      value = validated(p, value);
      if (value === null || p.value === value) continue;
      // OBS expands preset selections into their sliders. Apply every actual difference,
      // including a manual return to factory values within a non-default look.
      if (['preset','palette','physics','lighting','reaction','profile','transition'].includes(key)) change(key,value,duration);
      else setValue(key,value,duration);
    }
    if (!previous && !properties.reduced.value) multipleSplats(Math.floor(Math.random() * 20) + 5);
    previous = options;
  }
  window.addEventListener('fluidlySettings', event => update(event.detail));
  window.wallpaperRegisterAudioListener = receive => {
    window.addEventListener('fluidlySpectrum', ({detail}) => {
      if (!previous || document.hidden || !window.fluidReady || detail?.bands?.length !== 128) return;
      for (let i=0; i<128; i++) bands[i] = Math.min(1, detail.bands[i] * gain / 1000);
      receive(bands, edges);
    });
  };
  return {loadImage, removeImage, hasImage: () => !!imageURL};
})();
