const motionPreference = matchMedia("(prefers-reduced-motion: no-preference)");

const product = document.querySelector(".product-stage");
const powerButton = product.querySelector(".prototype-power");
const screenStatus = document.querySelector("#prototype-screen-status");
const press = document.querySelector(".press-animation");
const screenNavigation = document.querySelector(".screen-navigation");
const screens = ["Ready", "Recording", "Syncing", "Synced"];
let screenIndex = 0;

function showScreen(index) {
  screenIndex = (index + screens.length) % screens.length;
  const screen = screens[screenIndex];
  product.dataset.screen = screen.toLowerCase();
  powerButton.setAttribute("aria-pressed", String(screen === "Recording"));
  screenStatus.textContent = `Display demo · ${screen}`;
}

powerButton.addEventListener("click", () => {
  showScreen(screenIndex === 0 ? 1 : 0);
  if (motionPreference.matches && "getAnimations" in press) {
    press.classList.add("is-tapping");
    for (const animation of press.getAnimations({ subtree: true })) {
      animation.currentTime = 0;
      animation.play();
    }
  }
});
powerButton.hidden = false;
document.querySelector(".prototype-hint").hidden = false;

for (const arrow of screenNavigation.querySelectorAll("[data-screen-step]")) {
  arrow.addEventListener("click", () => showScreen(screenIndex + Number(arrow.dataset.screenStep)));
  arrow.hidden = false;
}

screenNavigation.addEventListener("keydown", (event) => {
  if (event.key !== "ArrowLeft" && event.key !== "ArrowRight") return;
  event.preventDefault();
  showScreen(screenIndex + (event.key === "ArrowLeft" ? -1 : 1));
});

if (motionPreference.matches && "IntersectionObserver" in window) {
  const reveal = new IntersectionObserver((entries) => {
    for (const { isIntersecting, target } of entries) {
      if (!isIntersecting) continue;
      reveal.unobserve(target);
      if (motionPreference.matches) {
        target.animate(
          [
            { opacity: 0.35, transform: "translateY(22px)" },
            { opacity: 1, transform: "translateY(0)" },
          ],
          { duration: 580, easing: "cubic-bezier(.2,.75,.25,1)" },
        );
      }
    }
  }, { threshold: 0.16 });

  document.querySelectorAll("[data-reveal]").forEach((item) => reveal.observe(item));
}

const demo = document.querySelector(".sync-demo");
const picker = demo.querySelector(".destination-picker");
const choices = picker.querySelectorAll(".destination");
const controls = demo.querySelector(".demo-controls");
const play = demo.querySelector(".demo-play");
const status = demo.querySelector(".demo-status");
const routeName = demo.querySelector("#route-destination");
const routeSymbol = demo.querySelector("#route-symbol");
const caption = demo.querySelector(".note-caption");
let selected = picker.querySelector('[aria-pressed="true"]');
let nextStep;

for (const choice of choices) {
  choice.addEventListener("click", () => {
    clearTimeout(nextStep);
    selected.setAttribute("aria-pressed", "false");
    choice.setAttribute("aria-pressed", "true");
    selected = choice;

    routeName.textContent = choice.dataset.destination;
    routeSymbol.replaceChildren(choice.querySelector(".destination-symbol").cloneNode(true));
    caption.textContent = choice.dataset.caption;
    status.textContent = choice.dataset.description;
    demo.dataset.step = "ready";
    play.removeAttribute("aria-disabled");
    play.textContent = "Play sync demo";
  });
}

for (const link of document.querySelectorAll("[data-demo-destination]")) {
  link.addEventListener("click", () => {
    const choice = Array.from(choices).find((item) => item.dataset.destination === link.dataset.demoDestination);
    choice?.click();
  });
}

play.addEventListener("click", () => {
  if (play.getAttribute("aria-disabled") === "true") return;

  const finish = () => {
    demo.dataset.step = "delivered";
    status.textContent = selected.dataset.arrival;
    play.removeAttribute("aria-disabled");
    play.textContent = "Replay sync demo";
  };

  if (!motionPreference.matches) {
    finish();
    return;
  }

  demo.dataset.step = "sending";
  status.textContent = "Sending the example recording over Wi-Fi…";
  play.textContent = "Syncing…";
  play.setAttribute("aria-disabled", "true");

  nextStep = setTimeout(() => {
    demo.dataset.step = "processing";
    status.textContent = "Supabase transcribes and polishes the sample…";
    nextStep = setTimeout(finish, 900);
  }, 800);
});

picker.hidden = false;
controls.hidden = false;
