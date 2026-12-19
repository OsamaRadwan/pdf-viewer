"use strict";

const screenLink = document.querySelector("#screen");
const enlarge = document.querySelector("#enlarge");
const reader = document.querySelector("#reader");
const themes = document.querySelector(".themes");
const zoom = document.querySelector("#zoom");
const fullSize = zoom.querySelector("a");
const preview = zoom.querySelector("img");
const copy = document.querySelector("#copy-hash");
const digest = document.querySelector("#digest");
const feedback = document.querySelector("#feedback");

function showTheme(mode) {
  const source = mode === "light" ? "./editor-light.png" : "./editor.png";
  reader.alt = "A field guide in " + mode + " mode with the edited title selected, highlighted text and a blue check mark.";
  reader.src = source;
  screenLink.href = enlarge.href = source;
  themes.querySelectorAll("button").forEach(button => {
    button.setAttribute("aria-pressed", String(button.dataset.mode === mode));
  });
}

themes.querySelectorAll("button").forEach(button => {
  button.addEventListener("click", () => showTheme(button.dataset.mode));
});
themes.hidden = false;

if (typeof zoom.showModal === "function") {
  for (const link of [screenLink, enlarge]) {
    link.setAttribute("aria-haspopup", "dialog");
    link.addEventListener("click", event => {
      if (event.ctrlKey || event.shiftKey || event.metaKey || event.altKey) return;
      event.preventDefault();
      preview.src = fullSize.href = reader.src;
      preview.alt = reader.alt;
      zoom.querySelector("h2").textContent = "PDF Viewer · " +
        themes.querySelector('[aria-pressed="true"]').textContent + " mode";
      zoom.showModal();
    });
  }
  zoom.querySelector("button").addEventListener("click", () => zoom.close());
  zoom.addEventListener("click", event => {
    if (event.target !== zoom) return;
    const rect = zoom.getBoundingClientRect();
    if (event.clientX < rect.left || event.clientX > rect.right ||
        event.clientY < rect.top || event.clientY > rect.bottom) zoom.close();
  });
}

if (navigator.clipboard?.writeText) {
  copy.hidden = false;
  copy.addEventListener("click", async () => {
    try {
      await navigator.clipboard.writeText(digest.textContent);
      feedback.textContent = "Checksum copied.";
    } catch {
      const range = document.createRange();
      range.selectNodeContents(digest);
      const selection = window.getSelection();
      selection.removeAllRanges();
      selection.addRange(range);
      feedback.textContent = "Checksum selected. Use your device’s Copy command.";
    }
  });
  copy.closest("details").addEventListener("toggle", () => { feedback.textContent = ""; });
}
