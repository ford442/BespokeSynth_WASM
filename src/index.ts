/**
 * BespokeSynth WASM Web Application Entry Point
 */

import './styles.css';
import { BespokeSynthApp } from './app/BespokeSynthApp';
import { installPublicApi } from './app/publicApi';

document.addEventListener('DOMContentLoaded', async () => {
  const app = new BespokeSynthApp();

  try {
    await app.init();
  } catch (error) {
    console.error('Application initialization failed:', error);
  }

  installPublicApi(app);

  // `pagehide`, not `beforeunload`: a cancelled "leave page?" prompt must not tear the app down.
  // A page entering the back/forward cache (`persisted`) comes back alive, so it is kept.
  window.addEventListener('pagehide', (event) => {
    app.handlePageHide(event.persisted);
  });
});

export { BespokeSynthApp };
