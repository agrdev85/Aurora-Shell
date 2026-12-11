(() => {
  const cfg = window.AURORA_SITE || {};
  const $ = (id) => document.getElementById(id);

  const menuToggle = $('menuToggle');
  const siteNav = $('siteNav');
  if (menuToggle && siteNav) {
    menuToggle.addEventListener('click', () => {
      const open = siteNav.classList.toggle('open');
      menuToggle.setAttribute('aria-expanded', open ? 'true' : 'false');
    });
    siteNav.querySelectorAll('a[href^="#"]').forEach((a) => {
      a.addEventListener('click', () => {
        siteNav.classList.remove('open');
        menuToggle.setAttribute('aria-expanded', 'false');
      });
    });
  }

  const backToTop = $('backToTop');
  const onScroll = () => {
    if (!backToTop) return;
    backToTop.classList.toggle('visible', window.scrollY > 500);
  };
  window.addEventListener('scroll', onScroll, { passive: true });
  onScroll();
  if (backToTop) {
    backToTop.addEventListener('click', () => {
      window.scrollTo({ top: 0, behavior: window.matchMedia('(prefers-reduced-motion: reduce)').matches ? 'auto' : 'smooth' });
    });
  }

  const sections = Array.from(document.querySelectorAll('main section[id]'));
  const navLinks = Array.from(document.querySelectorAll('.site-nav a[href^="#"]'));
  const setActive = () => {
    let current = '';
    for (const section of sections) {
      const rect = section.getBoundingClientRect();
      if (rect.top <= 140 && rect.bottom > 140) { current = section.id; break; }
    }
    navLinks.forEach((link) => {
      const id = link.getAttribute('href')?.slice(1);
      link.classList.toggle('active', id === current);
    });
  };
  window.addEventListener('scroll', setActive, { passive: true });
  setActive();

  async function copyText(text, button) {
    try {
      await navigator.clipboard.writeText(text);
      const old = button.textContent;
      button.textContent = 'Copiado';
      setTimeout(() => { button.textContent = old; }, 1400);
    } catch {
      const ta = document.createElement('textarea');
      ta.value = text; ta.style.position = 'fixed'; ta.style.opacity = '0';
      document.body.appendChild(ta); ta.select(); document.execCommand('copy'); ta.remove();
      const old = button.textContent;
      button.textContent = 'Copiado';
      setTimeout(() => { button.textContent = old; }, 1400);
    }
  }

  const wallet = cfg.donation?.wallet || $('walletAddress')?.textContent?.trim() || '';
  const contract = cfg.donation?.usdtContract || $('usdtContract')?.textContent?.trim() || '';
  if ($('walletAddress')) $('walletAddress').textContent = wallet;
  if ($('usdtContract')) $('usdtContract').textContent = contract;
  const copyWallet = $('copyWallet');
  const copyContract = $('copyContract');
  if (copyWallet) copyWallet.addEventListener('click', () => copyText(wallet, copyWallet));
  if (copyContract) copyContract.addEventListener('click', () => copyText(contract, copyContract));
  const checkSvg = '<svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" stroke-width="2.2" aria-hidden="true"><path d="M5 12.5l4.5 4.5L19 7.5"/></svg>';
  document.querySelectorAll('[data-copy]').forEach((btn) => {
    btn.addEventListener('click', async () => {
      const target = document.getElementById(btn.dataset.copy);
      if (!target) return;
      const text = target.innerText.trim();
      try {
        await navigator.clipboard.writeText(text);
      } catch {
        const ta = document.createElement('textarea');
        ta.value = text; ta.style.position = 'fixed'; ta.style.opacity = '0';
        document.body.appendChild(ta); ta.select(); document.execCommand('copy'); ta.remove();
      }
      const original = btn.innerHTML;
      btn.innerHTML = checkSvg;
      setTimeout(() => { btn.innerHTML = original; }, 1400);
    });
  });

  const explorer = $('openTxExplorer');
  if (explorer && wallet) explorer.href = `https://bscscan.com/address/${wallet}`;

  const donorList = $('donorList');
  const tierLabel = {
    semilla: 'Semilla',
    aliado: 'Aliado',
    patron: 'Patrón',
    patrocinador: 'Patrocinador',
    mecenas: 'Mecenas'
  };
  function escapeHtml(value) {
    return String(value || '')
      .replaceAll('&', '&amp;')
      .replaceAll('<', '&lt;')
      .replaceAll('>', '&gt;')
      .replaceAll('"', '&quot;')
      .replaceAll("'", '&#39;');
  }
  async function loadSupporters() {
    if (!donorList) return;
    try {
      const res = await fetch('./data/supporters.json', { cache: 'no-store' });
      if (!res.ok) throw new Error('No se pudo cargar');
      const data = await res.json();
      const supporters = Array.isArray(data.supporters) ? data.supporters : [];
      if (!supporters.length) {
        donorList.innerHTML = '<p class="empty">Aún no hay donantes verificados. Sé la primera persona en apoyar Aurora.</p>';
        return;
      }
      donorList.innerHTML = supporters.map((s) => {
        const name = escapeHtml(s.anonymous ? 'Anónimo' : (s.name || 'Anónimo'));
        const tier = String(s.tier || 'semilla').toLowerCase();
        const label = escapeHtml(tierLabel[tier] || 'Apoyo');
        const since = escapeHtml(s.since || '');
        const msg = escapeHtml(s.message || '');
        const meta = [since ? `Desde ${since}` : '', msg].filter(Boolean).join(' · ');
        return `
          <div class="donor">
            <div>
              <p class="donor-name">${name}</p>
              ${meta ? `<p class="donor-meta">${meta}</p>` : ''}
            </div>
            <span class="badge t-${escapeHtml(tier)}">${label}</span>
          </div>`;
      }).join('');
    } catch {
      donorList.innerHTML = '<p class="empty">No se pudo cargar la lista de donantes en este momento.</p>';
    }
  }
  loadSupporters();

  const form = $('donationForm');
  const status = $('formStatus');
  function setStatus(text, kind) {
    if (!status) return;
    status.textContent = text;
    status.className = `form-status ${kind || ''}`.trim();
  }
  function isValidEmail(email) {
    return /^[^\s@]+@[^\s@]+\.[^\s@]+$/.test(email);
  }
  function isValidTxHash(hash) {
    return /^0x[a-fA-F0-9]{64}$/.test(hash);
  }
  if (form) {
    form.addEventListener('submit', async (e) => {
      e.preventDefault();
      const website = $('website')?.value?.trim() || '';
      if (website) { setStatus('Registro recibido.', 'ok'); form.reset(); return; }

      const displayName = $('displayName')?.value?.trim() || '';
      const email = $('email')?.value?.trim() || '';
      const amount = Number($('amount')?.value || 0);
      const txHash = $('txHash')?.value?.trim() || '';
      const message = $('message')?.value?.trim() || '';
      const consentPublic = Boolean($('consentPublic')?.checked);
      const anonymous = Boolean($('anonymous')?.checked);

      if (displayName.length < 2) return setStatus('Escribe un nombre público o alias.', 'err');
      if (!isValidEmail(email)) return setStatus('Email inválido.', 'err');
      if (!Number.isFinite(amount) || amount < (cfg.donation?.minAmount || 2)) return setStatus('El importe mínimo es 2 USDT.', 'err');
      if (!isValidTxHash(txHash)) return setStatus('El hash debe ser un hash válido de BscScan (0x + 64 caracteres).', 'err');
      if (!consentPublic) return setStatus('Necesitamos tu consentimiento para publicar tu nombre/nivel si se verifica.', 'err');

      const supabase = cfg.supabase || {};
      if (!supabase.url || supabase.url.includes('TU-PROYECTO') || !supabase.anonKey || supabase.anonKey.includes('TU_SUPABASE_ANON_KEY')) {
        setStatus('El formulario aún no está configurado. Crea el proyecto Supabase y coloca la URL y anon key en site/config.js.', 'err');
        return;
      }

      const endpoint = `${supabase.url.replace(/\/$/, '')}/functions/v1/${supabase.functionName || 'donation-submit'}`;
      setStatus('Enviando registro...', '');
      const submitBtn = form.querySelector('button[type="submit"]');
      if (submitBtn) submitBtn.disabled = true;
      try {
        const res = await fetch(endpoint, {
          method: 'POST',
          headers: {
            'Content-Type': 'application/json',
            'apikey': supabase.anonKey,
            'Authorization': `Bearer ${supabase.anonKey}`
          },
          body: JSON.stringify({
            display_name: displayName,
            email,
            amount_usdt: amount,
            network: 'BEP20',
            tx_hash: txHash,
            message,
            consent_public: consentPublic,
            anonymous
          })
        });
        const data = await res.json().catch(() => ({}));
        if (!res.ok) throw new Error(data.error || 'No se pudo enviar el registro.');
        setStatus('Registro recibido. Se publicará después de verificar la transacción.', 'ok');
        form.reset();
      } catch (err) {
        setStatus(err.message || 'No se pudo enviar el registro.', 'err');
      } finally {
        if (submitBtn) submitBtn.disabled = false;
      }
    });
  }

  const revealEls = document.querySelectorAll('.section-head, .grid-3 .card, .tier, .stat-card, .install-box, .donate-panel');
  if ('IntersectionObserver' in window && !window.matchMedia('(prefers-reduced-motion: reduce)').matches) {
    revealEls.forEach((el, i) => {
      el.classList.add('reveal');
      el.style.transitionDelay = `${(i % 3) * 90}ms`;
    });
    const revealIo = new IntersectionObserver((entries) => {
      entries.forEach((entry) => {
        if (entry.isIntersecting) {
          entry.target.classList.add('visible');
          revealIo.unobserve(entry.target);
        }
      });
    }, { threshold: 0.12 });
    revealEls.forEach((el) => revealIo.observe(el));
  }

  /* Looks carousel: small cards, paged by visible count, drag + keys + autoplay. */
  const carousel = $('looksCarousel');
  const viewport = $('looksViewport');
  const track = $('looksTrack');
  const prevBtn = $('looksPrev');
  const nextBtn = $('looksNext');
  const dotsBox = $('looksDots');
  if (carousel && viewport && track) {
    const cards = Array.from(track.children);
    const reduced = window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    let index = 0;
    let timer = null;

    const perView = () => {
      const card = cards[0];
      if (!card || !viewport) return 1;
      const g = parseFloat(getComputedStyle(track).gap) || 0;
      return Math.max(1, Math.floor((viewport.clientWidth + g) / (card.offsetWidth + g)));
    };
    const maxIndex = () => Math.max(0, cards.length - perView());

    function buildDots() {
      dotsBox.innerHTML = '';
      for (let i = 0; i <= maxIndex(); i++) {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'looks-dot' + (i === index ? ' active' : '');
        b.setAttribute('aria-label', `Ir a la posición ${i + 1}`);
        b.addEventListener('click', () => { goTo(i); restart(); });
        dotsBox.appendChild(b);
      }
    }

    function render() {
      const card = cards[0];
      const gap = parseFloat(getComputedStyle(track).gap) || 0;
      const step = card ? card.offsetWidth + gap : 0;
      track.style.transform = `translateX(${-index * step}px)`;
      if (prevBtn) prevBtn.disabled = index <= 0;
      if (nextBtn) nextBtn.disabled = index >= maxIndex();
      Array.from(dotsBox.children).forEach((d, i) => d.classList.toggle('active', i === index));
    }

    function goTo(i) {
      index = Math.min(Math.max(0, i), maxIndex());
      render();
    }

    function next() { goTo(index >= maxIndex() ? 0 : index + 1); }
    function prev() { goTo(index - 1); }

    function stop() { if (timer) { clearInterval(timer); timer = null; } }
    function start() {
      stop();
      if (reduced) return;
      timer = setInterval(next, 4200);
    }
    function restart() { start(); }

    if (prevBtn) prevBtn.addEventListener('click', () => { prev(); restart(); });
    if (nextBtn) nextBtn.addEventListener('click', () => { next(); restart(); });
    viewport.addEventListener('keydown', (e) => {
      if (e.key === 'ArrowRight') { next(); restart(); }
      if (e.key === 'ArrowLeft') { prev(); restart(); }
    });
    carousel.addEventListener('mouseenter', stop);
    carousel.addEventListener('mouseleave', start);
    carousel.addEventListener('focusin', stop);
    carousel.addEventListener('focusout', start);

    let startX = null;
    viewport.addEventListener('pointerdown', (e) => { startX = e.clientX; stop(); });
    viewport.addEventListener('pointerup', (e) => {
      if (startX === null) return;
      const dx = e.clientX - startX;
      startX = null;
      if (Math.abs(dx) > 42) { if (dx < 0) next(); else prev(); }
      restart();
    });
    viewport.addEventListener('pointercancel', () => { startX = null; restart(); });

    let resizeTimer = null;
    window.addEventListener('resize', () => {
      clearTimeout(resizeTimer);
      resizeTimer = setTimeout(() => { index = Math.min(index, maxIndex()); buildDots(); render(); }, 120);
    });

    buildDots();
    render();
    start();
  }
})();
