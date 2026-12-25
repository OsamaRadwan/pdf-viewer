"use strict";

const screenLink = document.querySelector("#screen");
const enlarge = document.querySelector("#enlarge");
const reader = document.querySelector("#reader");
const controls = document.querySelectorAll(".themes");
const zoom = document.querySelector("#zoom");
const fullSize = zoom.querySelector("a");
const preview = zoom.querySelector("img");
const feedback = document.querySelector("#feedback");
const screenshots = {
  windows: {
    dark: ["editor.png", "Windows editor in dark mode with a selected title, a highlight and a blue check mark."],
    light: ["editor-light.png", "Windows editor in light mode with a selected title, a highlight and a blue check mark."]
  },
  linux: {
    dark: ["linux-editor.png", "Linux editor in dark mode with a selected title, a yellow highlight and a pen stroke."],
    light: ["linux-reading.png", "Linux reader in light mode with page thumbnails beside a field guide."]
  }
};

const platform = navigator.userAgentData?.platform || navigator.platform || "";
let os = /^linux/i.test(platform) && !/android|cros/i.test(navigator.userAgent) ? "linux" : "windows";
let mode = "dark";

function updatePreview() {
  const [file, description] = screenshots[os][mode];
  document.querySelector("#windows").classList.toggle("primary", os === "windows");
  document.querySelector("#debian").classList.toggle("primary", os === "linux");
  reader.alt = description;
  reader.width = os === "linux" ? 1120 : 1084;
  reader.height = os === "linux" ? 820 : 751;
  reader.src = screenLink.href = enlarge.href = "./" + file;
  for (const group of controls) {
    for (const button of group.querySelectorAll("button")) {
      const active = button.dataset.os === os || button.dataset.mode === mode;
      button.setAttribute("aria-pressed", String(active));
    }
  }
}

for (const group of controls) {
  group.hidden = false;
  for (const button of group.querySelectorAll("button")) {
    button.addEventListener("click", () => {
      os = button.dataset.os || os;
      mode = button.dataset.mode || mode;
      updatePreview();
    });
  }
}
updatePreview();

if (typeof zoom.showModal === "function") {
  for (const link of [screenLink, enlarge]) {
    link.setAttribute("aria-haspopup", "dialog");
    link.addEventListener("click", event => {
      if (event.ctrlKey || event.shiftKey || event.metaKey || event.altKey) return;
      event.preventDefault();
      preview.src = fullSize.href = reader.src;
      preview.alt = reader.alt;
      preview.width = reader.width;
      preview.height = reader.height;
      zoom.querySelector("h2").textContent = "PDF Viewer · " +
        (os === "linux" ? "Linux" : "Windows") + " · " + mode + " mode";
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
  for (const button of document.querySelectorAll(".hash button")) {
    const digest = button.previousElementSibling;
    button.hidden = false;
    button.addEventListener("click", async () => {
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
  }
  feedback.closest("details").addEventListener("toggle", () => { feedback.textContent = ""; });
}
