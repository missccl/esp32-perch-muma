import adapter from '@sveltejs/adapter-static';
import { vitePreprocess } from '@sveltejs/vite-plugin-svelte';

// GitHub project Pages serves the site under /<repo>, not at the domain root.
// actions/configure-pages sets BASE_PATH to that prefix (empty for a user site).
const rawBase = (process.env.BASE_PATH || '').trim().replace(/\/$/, '');
const base = rawBase === '' || rawBase === '/' ? '' : rawBase.startsWith('/') ? rawBase : `/${rawBase}`;

/** @type {import('@sveltejs/kit').Config} */
const config = {
	preprocess: vitePreprocess(),

	kit: {
		// No fallback: every route is prerendered, and a fallback page would
		// overwrite the prerendered index.html with an empty SPA shell,
		// dropping the title, meta tags and JSON-LD from the served markup.
		adapter: adapter(),
		paths: {
			base,
			// Root hosting (local preview, a user/org site) keeps portable relative
			// URLs. A project-site prefix needs root-absolute /<repo>/... URLs so
			// the firmware fetch still hits this site from GitHub's 404 page.
			relative: base === ''
		}
	}
};

export default config;
