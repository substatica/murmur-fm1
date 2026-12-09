/* SPDX-License-Identifier: GPL-3.0-only
   murmur's part of the web installer (fm1.toml install_app; fm1-base's tools/make_site.py inlines it as the page's
   APP): no steps around the install, only a box at the top of the page, under the title, with the hardware an FM-1
   needs for audio in. Its links open in a new tab, so following one never leaves an install half done. */
(() => {
  const tab = ' target="_blank" rel="noopener"', note = '<span class="sr"> (opens in a new tab)</span>';
  const link = (sku, store) => `<a href="https://referrals.substatica.com/?sku=${sku}"${tab}>${store}${note}</a>`;
  const box = document.createElement("section");
  box.setAttribute("aria-labelledby", "hwh");
  box.style.cssText = "border: 2px solid var(--accent); border-radius: 10px; padding: 12px 14px; margin: 0 0 24px;";
  box.innerHTML = `
    <h2 id="hwh" style="margin: 0 0 8px; color: var(--accent);">Hardware required for audio input</h2>
    <p style="margin: 0 0 8px;"><strong>murmur makes no sound of its own.</strong> It's an effect, so it needs audio
      coming in. From a computer, the USB cable is enough. Without a computer, you need two things:</p>
    <ul style="margin: 0 0 8px; padding-left: 20px;">
      <li><strong>A USB sound card:</strong> ${link("usb-sound-card", "Amazon")},
        ${link("ali-express-usb-sound-card", "AliExpress")}</li>
      <li><strong>A USB charge splitter cable</strong> to power it, because the FM-1 doesn't power its USB port:
        ${link("usb-charge-splitter", "Amazon")}, ${link("ali-express-usb-charge-splitter", "AliExpress")}</li>
    </ul>
    <p class="small" style="margin: 0;">Plug the sound card into the FM-1, hold HOME and set INPUT to INTERFACE. These
      are referral links: buying through them supports murmur.</p>`;
  document.querySelector("main h1").after(box);
  return null;
})()
