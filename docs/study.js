// All measurements and assets are local so the study also works from file://.
(() => {
  'use strict';
  const {summary = [], motion = [], ablation = [], images = [], historical = [],
    context = [], studio = [], run = {}} = window.CHAMP || {};
  const $ = id => document.getElementById(id);
  const text = (id, value) => { $(id).textContent = value; };
  const el = (tag, cls, content) => {
    const node = document.createElement(tag);
    if (cls) node.className = cls;
    if (content !== undefined) node.textContent = content;
    return node;
  };
  const number = value => value == null || String(value).trim() === '' ? NaN : Number(value);
  const fmt = (v, places = 2) => Number.isFinite(number(v)) ? number(v).toLocaleString('en-US', {
    minimumFractionDigits: places, maximumFractionDigits: places
  }) : '—';
  const count = v => fmt(v, 0);
  const detail = v => number(v) > 0 && number(v) < .0001 ? '<0.0001' : fmt(v, 4);
  const modes = ['dx11', 'dx12', 'fast'];
  const label = {dx11: 'D3D11', dx12: 'D3D12 port', fast: 'D3D12 tuned'};
  const counts = [1,128,256,512,1024,2048,4096];
  const features = [[1,'Wave sums'],[2,'Active lights'],[4,'Angular index'],[8,'Lean resolve']];
  const maskName = m => features.filter(([bit]) => number(m) & bit).map(([,name]) => name).join(' + ') || 'Port baseline';
  const row = (mode, lights = 4096, depth = 1, width = 3840) => summary.find(
    r => r.mode === mode && +r.lights === lights && +r.depth === depth &&
      +r.width === width && +r.height === width * 9 / 16);
  const wall = r => number(r?.fps) > 0 ? 1000 / +r.fps : NaN;
  const equivalent = r => number(r?.equivalent_fps) || (number(r?.median_ms) > 0 ? 1000 / +r.median_ms : NaN);
  const table = (id, head, body, selected = -1) => {
    const result = el('table');
    const header = result.createTHead().insertRow();
    head.forEach(title => {
      const th = el('th', '', title);
      th.scope = 'col';
      header.append(th);
    });
    const rows = result.createTBody();
    body.forEach((values, i) => {
      const tr = rows.insertRow();
      if (i === selected) tr.className = 'selected';
      values.forEach((value, j) => {
        const cell = el(j ? 'td' : 'th', '', value);
        if (!j) cell.scope = 'row';
        tr.append(cell);
      });
    });
    $(id).replaceChildren(body.length ? result : el('p', 'fine', 'No measurements in this selection.'));
  };
  function controls(key, initial, render) {
    const buttons = Array.from(document.querySelectorAll('button[data-' + key + ']'));
    const update = value => {
      buttons.forEach(b => b.setAttribute('aria-pressed', String(b.dataset[key] === String(value))));
      render(value);
    };
    buttons.forEach(b => b.addEventListener('click', () => update(b.dataset[key])));
    update(initial);
  }

  // The five images share one capture time and one point of interest.
  const strip = $('motion-strip');
  const poses = {
    '00': ['Face and torso lit by the first amber lights at 0 seconds',
      "At the opening, trace the shadow under the chin and across the chest. Etienne's leaves these areas darker than the offline DXR reference."],
    '27': ['Blue light across the shoulder at 27 seconds',
      "At 27 seconds, compare the cyan light under the arm with the bright side of the shoulder. The wall also reveals the different room materials in Unreal."],
    '42': [strip.querySelector('img').alt, $('motion-cue').textContent]
  };
  controls('pose', '42', time => {
    if (time === strip.dataset.time) return;
    const [alt, cue] = poses[time];
    strip.dataset.time = time;
    for (const link of strip.querySelectorAll('a')) {
      const file = 'motion/' + link.dataset.renderer + '-' + time + '.png';
      const image = link.querySelector('img');
      link.href = file;
      image.alt = alt;
      image.src = file;
    }
    text('motion-cue', cue);
  });
  controls('detail', 'full', level => strip.classList.toggle('close', level === 'close'));
  $('motion-controls').hidden = false;

  // Keep the original raster files intact. Both layers share every transform.
  const divider = $('slider');
  const help = $('load').textContent;
  function divide() {
    const left = divider.value;
    $('photo').style.setProperty('--pos', left + '%');
    divider.setAttribute('aria-valuetext', left + '% ' + label[$('a').value] + ' and ' +
      (100 - left) + '% ' + label[$('b').value]);
  }
  function select(side) {
    const name = $(side).value;
    const upper = side.toUpperCase();
    const img = $('image' + upper);
    const url = 'frames/' + name + '.png';
    if (img.getAttribute('src') !== url) img.src = url;
    img.alt = label[name] + ' rendering of the gallery at 4K';
    $('open' + upper).href = url;
    $('open' + upper).setAttribute('aria-label', 'Open ' + label[name] + ' in 4K');
    text('label' + upper, label[name]);
  }
  function status() {
    const broken = ['imageA','imageB'].some(id => $(id).complete && !$(id).naturalWidth);
    text('load', broken ? 'A capture could not be loaded. Check the original PNG links.' : help);
  }
  function showImages() {
    select('a'); select('b'); divide(); status();
  }
  for (const id of ['a','b']) {
    modes.forEach(mode => $(id).add(new Option(label[mode], mode)));
    $(id).value = id === 'a' ? 'dx11' : 'fast';
    $(id).addEventListener('change', () => {
      if ($('a').value === $('b').value) {
        const other = id === 'a' ? 'b' : 'a';
        $(other).value = modes.find(k => label[k] === $('label' + id.toUpperCase()).textContent);
      }
      showImages();
    });
    const image = $('image' + id.toUpperCase());
    image.addEventListener('error', status);
    image.addEventListener('load', status);
  }
  $('swap').addEventListener('click', () => {
    const old = $('a').value;
    $('a').value = $('b').value;
    $('b').value = old;
    showImages();
  });
  divider.addEventListener('input', divide);
  showImages();
  const zooms = {all:[1,50,50], lights:[3.8,53,18], figure:[5.5,50,56], feet:[5,50,83], floor:[5,57,98]};
  controls('zoom','all', key => {
    const [scale, x, y] = zooms[key];
    const style = $('photo').style;
    style.setProperty('--scale', scale);
    style.setProperty('--origin', x + '% ' + y + '%');
  });

  // GPU timestamps at queue depth one. Never substitute a wall-clock rate here.
  if (!summary.length) {
    $('warning').hidden = false;
    text('warning','The timing data are unavailable. Open the field notes or check data/results.js.');
  }
  text('gpu', run.gpu || 'Native 4K');
  const full = modes.map(mode => row(mode));
  modes.forEach((mode,i) => {
    const item = el('div', mode);
    const value = el('strong','',fmt(full[i]?.median_ms));
    value.append(el('small','',' ms'));
    item.append(el('span','',label[mode]), value);
    $('facts').append(item);
  });
  $('facts').append(el('p','', 'Median GPU time per frame at 4K with 4,096 lights and one frame in flight.'));
  counts.forEach(n => {
    const button = el('button','',count(n));
    button.dataset.count = n;
    $('populations').append(button);
  });
  controls('count',4096, value => {
    const n = Number(value);
    const series = modes.map(mode => row(mode,n));
    const end = Math.max(5, 5*Math.ceil(Math.max(...series.map(r => +r?.p95_ms || +r?.median_ms || 0))/5));
    const axis = el('div','bar axis');
    axis.append(el('span','','Renderer'));
    const ticks = el('div','ticks');
    [0,.25,.5,.75,1].forEach(t => ticks.append(el('span','',String(end*t))));
    axis.append(ticks, el('span','','Med. ms'),el('span','','P95 ms'),el('span','','Eq. FPS'));
    $('bars').replaceChildren(axis);
    modes.forEach((mode,i) => {
      const r = series[i];
      const strip = el('div','bar ' + mode);
      const line = el('div','track');
      const fill = el('i');
      const marker = el('i','marker');
      fill.style.width = (100 * (+r?.median_ms || 0) / end) + '%';
      marker.style.left = (100 * (+r?.p95_ms || 0) / end) + '%';
      line.setAttribute('aria-hidden','true');
      if (r) line.append(fill, marker);
      strip.append(el('span','',label[mode]),line,el('b','',fmt(r?.median_ms)),
        el('b','',fmt(r?.p95_ms)),el('b','',fmt(equivalent(r))));
      $('bars').append(strip);
    });
    const [original,port,tuned] = series.map(r => number(r?.median_ms));
    function change(a,b) {
      const pct = 100*(b-a)/a;
      if (Math.abs(pct) < .05) return 'changed by less than 0.05%';
      return (pct < 0 ? 'fell by ' : 'rose by ') + fmt(Math.abs(pct),1) + '%';
    }
    text('finding',series.every(Boolean) ?
      'With ' + count(n) + (n===1?' light':' lights') + ', median GPU time ' + change(original,port) +
      ' from D3D11 to the D3D12 port. With shader tuning it ' + change(port,tuned) + ' relative to the port.' :
      'A dash marks an unavailable measurement.');
  });
  controls('unit','ms', unit => {
    const metric = unit === 'fps' ? equivalent : r => r?.median_ms;
    table('counts',['Lights', ...modes.map(m => label[m])],
      counts.map(n => [count(n),...modes.map(k => fmt(metric(row(k,n))))]));
  });

  // Current Study 02 follow-ups. Never fill gaps here from the Study 01 archive.
  const peers = context.filter(r => +r.lights === 4096 && +r.width === 3840 && +r.height === 2160);
  const peer = method => peers.find(r=>r.method===method);
  const comparison = [
    ['Champ · D3D12 tuned','Render queue',row('fast')],
    ['Path tracing · 1 sample','DXR queue',peer('pt')],
    ['DXR + RR Quality','DXR queue',peer('quality')],
    ['UE 5.8 · MegaLights','Engine frame',peer('ue')]
  ];
  table('contextTable',['Renderer','GPU scope','Frames','Median ms','Eq. FPS','P95 ms'],
    comparison.map(([name,scope,r])=>[name,scope,count(r?.frames ?? r?.n),fmt(r?.median_ms),
      fmt(r?.fps_at_median_ms ?? equivalent(r)),fmt(r?.p95_ms)]));
  if (peer('quality')?.rr_ms) text('reconstruction','The reconstruction stage took ' +
    fmt(peer('quality').rr_ms) + ' ms at the median in this run.');
  if (peer('ue')?.megalights_ms) text('engineTime','The MegaLights stage took ' +
    fmt(peer('ue').megalights_ms) + ' ms at the median. The profiler data include one zero reading for that stage.');

  // Throughput uses completed frames over the whole batch at depth three.
  controls('width',3840, value => {
    const width = Number(value);
    $('throughputGrid').replaceChildren();
    [128,4096].forEach(n => {
      const part = el('div');
      const id = 'wall' + n;
      const box = el('div','scroll');
      box.id = id;
      box.tabIndex = 0;
      box.setAttribute('aria-label','Measured rates at ' + count(n) + ' lights');
      part.append(el('h4','',count(n) + ' lights'),box);
      $('throughputGrid').append(part);
      table(id,['Renderer','FPS','Wall ms','GPU ms'],modes.map(m => {
        const r = row(m,n,3,width);
        return [label[m],fmt(r?.fps),fmt(wall(r)),fmt(r?.median_ms)];
      }));
    });
  });
  const moving = motion.filter(r => +r.width === 3840 && +r.depth === 3 && +r.lights === 4096);
  $('moving').hidden = !moving.length;
  table('motion02',['Renderer','FPS','Wall ms','GPU ms','GPU P95 ms'],
    moving.map(r => [label[r.mode],fmt(r.fps),fmt(wall(r)),fmt(r.median_ms),fmt(r.p95_ms)]));

  // Small geometric diagrams are schematic, independent of the timing data.
  function svg(id,shape,attributes) {
    const item = document.createElementNS('http://www.w3.org/2000/svg',shape);
    for (const [k,v] of Object.entries(attributes)) item.setAttribute(k,v);
    $(id).append(item);
  }
  for (let x=0;x<8;x++) for (let y=0;y<4;y++) {
    svg('block','circle',{cx:14+x*16,cy:34+y*16,r:2.7+1.6*Math.cos(x*.9-y),fill:'#227f8b'});
  }
  svg('block','path',{d:'M148 58h37m-7-6 7 6-7 6',fill:'none',stroke:'#585e5b','stroke-width':1.5});
  svg('block','use',{href:'#sun',x:198,y:41,width:34,height:34});
  for(let i=0;i<11;i++) svg('rays','circle',{
    cx:22+20*i,cy:22+8*Math.sin(i*.65),r:3.75,fill:i===9?'#e74720':'#939b97'});
  svg('rays','path',{d:'M12 98H236',stroke:'#969e99','stroke-width':1.5});
  svg('rays','path',{d:'M21 57 84 98l118-80',fill:'none',stroke:'#227f8b','stroke-width':1.9});
  svg('rays','circle',{cx:21,cy:57,r:5,fill:'#1d211f'});
  svg('rays','path',{d:'M84 98v-42',stroke:'#969e99','stroke-dasharray':'3 3'});

  const winner = number(run.winner);
  text('choice', Number.isFinite(winner) ?
    'A 45-frame pilot on this laptop selected “' + maskName(winner) + '”. The tuned renderer then ran separately in the main comparison. The table shows the shader combinations tested at 4K.' :
    'The table shows shader combinations tested at 4K.');
  const tests = ablation.filter(r => +r.lights===4096 && +r.width===3840 && +r.depth===1);
  table('ablation',['Shader switches','Mask','Median ms','Eq. FPS','Lighting','Models','Resolve'],
    tests.map(r=>[maskName(r.mask) + (+r.mask===winner?' · selected':''),r.mask,fmt(r.median_ms),
      fmt(equivalent(r)),fmt(r.lighting_ms),fmt(r.models_ms),fmt(r.resolve_ms)]),
    tests.findIndex(r=>+r.mask===winner));

  // Independent sliders compare static crops, keeping the image scale fixed.
  for (const key of ['body','floor']) {
    const slider = $(key+'Slider');
    const slide = () => {
      $(key+'Photo').style.setProperty('--pos',slider.value+'%');
      slider.setAttribute('aria-valuetext',slider.value+'% Standard and '+(100-slider.value)+'% Detail');
    };
    slider.addEventListener('input',slide);
    slide();
  }
  const studioRow = (mode,n=4096) => studio.find(r => r.mode===mode && +r.lights===n &&
    +r.depth===3 && +r.width===3840 && +r.height===2160);
  const standard=studioRow('standard'), detailed=studioRow('detail'), cinema=studioRow('cinema');
  const delta = (a,b) => number(b?.median_ms) - number(a?.median_ms);
  table('studioTable',['Lights','Standard ms','Detail ms','Δ GPU ms','Standard FPS','Detail FPS'],
    counts.map(n => {
      const a=studioRow('standard',n), b=studioRow('detail',n);
      const diff=delta(a,b);
      return [count(n),fmt(a?.median_ms),fmt(b?.median_ms),(diff>0?'+':'')+fmt(diff),fmt(a?.fps),fmt(b?.fps)];
    }),counts.indexOf(4096));
  text('studioCost',standard && detailed ?
    'With 4,096 lights, median GPU time went from '+fmt(standard.median_ms)+' ms to '+
    fmt(detailed.median_ms)+' ms. Measured throughput moved from '+fmt(standard.fps)+
    ' to '+fmt(detailed.fps)+' FPS with detailed shadows.' :
    'The Studio runs use the same camera and light counts with two shadow settings. Dashes mark unavailable measurements.');
  const mainRate=row('fast',4096,3)?.fps;
  text('scopeStudio', mainRate ?
    'The earlier '+fmt(mainRate)+' FPS result belongs to the main D3D12 tuning test at 4K. Studio has its own standard-shadow run for comparison.' :
    'The main D3D12 tuning test and this Studio test use separate runs.');
  text('cinemaRate',cinema ?
    'The moving scene reached '+fmt(cinema.fps)+' measured offscreen FPS, with a median GPU time of '+
    fmt(cinema.median_ms)+' ms and a P95 of '+fmt(cinema.p95_ms)+' ms. This run uses the cinematic lighting sequence.' :
    'The cinema test samples a moving ceiling separately from the fixed Studio pose.');

  const settings = {'--no-shadows':'Shadows off','--no-gi':'Indirect off','--individual':'Individual'};
  controls('pair','dx12',mode => {
    const ref = mode === 'dx12' ? 'dx11':'dx12';
    const pairs = images.filter(r => (r.mode===mode && r.reference===ref) || (r.mode===ref && r.reference===mode));
    const regular = pairs.filter(r=>!r.flags);
    const other = regular.filter(r=>+r.time!==24 && +r.lights===4096).sort((a,b)=>a.time-b.time);
    const flags = pairs.filter(r=>r.flags);
    const cols = ['RGB RMS','P99','Max','Changed pixels'];
    const metrics = r=>[detail(r.rms),fmt(r.p99,0),fmt(r.max_delta,0),detail(r.changed_pct)+'%'];
    table('imageStats',['Lights',...cols],regular.filter(r=>+r.time===24)
      .sort((a,b)=>a.lights-b.lights).map(r=>[count(r.lights),...metrics(r)]));
    $('otherChecks').hidden=!other.length;
    table('otherTimes',['Time (s)',...cols],other.map(r=>[fmt(r.time),...metrics(r)]));
    $('flagChecks').hidden=!flags.length;
    table('flags',['Control','Lights','Time (s)',...cols],flags.map(
      r=>[settings[r.flags] || r.flags,count(r.lights),fmt(r.time),...metrics(r)]));
  });

  const batch = full.find(Boolean);
  text('sampling', batch ? 'At 4K with 4,096 lights, the ' + label[batch.mode] +
    ' depth-one result covers ' + count(batch.frames) + ' timed frames across ' + count(batch.rounds) +
    ' rounds. The timing CSV records the sample counts for every configuration.' : '');
  const oldNames = {champ:'Champ',exhaustive:'Champ individual',pt:'DXR · 1 sample',ris:'DXR · 8 candidates',
    quality:'Ray Reconstruction Quality',resample:'8 candidates + RR Quality',performance:'RR Performance',
    native:'RR Native',ue:'Unreal MegaLights',full:'Unreal full rate'};
  const old = historical.filter(r=>+r.lights===4096);
  $('history').hidden=!old.length;
  table('historical',['Study 01','Median ms','Eq. FPS','P95 ms'],old.map(
    r=>[oldNames[r.method] || r.method,fmt(r.median_ms),fmt(r.fps_at_median_ms),fmt(r.p95_ms)]));
})();
