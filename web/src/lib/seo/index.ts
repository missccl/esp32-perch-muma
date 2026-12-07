import { env } from '$env/dynamic/public';

// Set by the GitHub Pages workflow (origin plus /<repo>). Empty for local preview.
export const SITE_URL = (env.PUBLIC_SITE_URL || '').replace(/\/$/, '');
export const CANONICAL_URL = SITE_URL;
export const SITE_NAME = 'Lyrebird SpotPear 1.54 版';
export const SITE_TITLE = 'Lyrebird SpotPear 1.54 — 經瀏覽器燒錄的小鳥雷達';
export const SITE_LOCALE = 'zh_HK';

export const SITE_DESCRIPTION =
	'適用於 SpotPear ESP32-S3-AI-1.54-MUMA 的小鳥雷達。' +
	'裝置透過鳥類鳴管物理模型實時合成 2423 種鳥類、12724 個音節，' +
	'並以兩顆按鍵完成聽聲識鳥。連接開發板，即可透過 Web Serial 從此頁面燒錄。';

export const SITE_KEYWORDS =
	'Lyrebird, PERCH, 小鳥雷達, 鳥鳴合成, 鳥類鳴管模型, Mindlin-Laje 振盪器, 物理建模合成, ' +
	'生物聲學, SpotPear, ESP32-S3-AI-1.54-MUMA, ESP32-S3, ST7789, ES8311, ' +
	'Web Serial, 韌體燒錄, PlatformIO, 生成音訊, 嵌入式音訊, DSP, 創意編程, ' +
	'媒體藝術, Shahab Nedaei, variable.gallery';

export const ARTIST = {
	name: 'Shahab Nedaei',
	url: 'https://shahabnedaei.variable.gallery',
	sameAs: ['https://github.com/sha5b']
};

export const PARENT_PROJECT = {
	name: 'Lyrebird 瀏覽器版',
	url: 'https://lyrebird.variable.gallery'
};

export const REPO_URL = 'https://github.com/missccl/esp32-perch-muma';

export const LICENCE = {
	name: 'CC BY-NC-SA 4.0',
	url: 'https://creativecommons.org/licenses/by-nc-sa/4.0/'
};

export const OG_IMAGE = SITE_URL ? `${SITE_URL}/og-card.png` : '/og-card.png';
export const OG_IMAGE_WIDTH = 1200;
export const OG_IMAGE_HEIGHT = 630;
export const OG_IMAGE_ALT = 'Lyrebird 標誌及裝置端合成的 2423 種鳥類、12724 個音節與 2442 首鳴唱。';

export function jsonLd(): string {
	return JSON.stringify({
		'@context': 'https://schema.org',
		'@graph': [
			{
				'@type': 'Person',
				'@id': '/#artist',
				name: ARTIST.name,
				url: ARTIST.url,
				sameAs: ARTIST.sameAs
			},
			{
				'@type': 'WebSite',
				'@id': '/#website',
				url: SITE_URL || '/',
				name: SITE_NAME,
				description: SITE_DESCRIPTION,
				inLanguage: 'zh-Hant-HK',
				author: { '@id': '/#artist' },
				publisher: { '@id': '/#artist' }
			},
			{
				'@type': 'WebApplication',
				'@id': '/#app',
				url: SITE_URL || '/',
				name: SITE_NAME,
				description: SITE_DESCRIPTION,
				applicationCategory: 'DeveloperApplication',
				operatingSystem: '支援 Web Serial 的 Chrome、Edge 或 Opera 瀏覽器',
				browserRequirements: '需要支援 Web Serial API',
				isAccessibleForFree: true,
				isPartOf: { '@id': '/#website' },
				author: { '@id': '/#artist' },
				isBasedOn: PARENT_PROJECT.url,
				about: { '@id': '/#firmware' },
				featureList: [
					'透過 Web Serial 燒錄 SpotPear ESP32-S3-AI-1.54-MUMA',
					'寫入前檢查晶片，只允許匹配的 ESP32-S3 韌體',
					'無需音訊樣本，裝置端實時合成 2423 種鳥類'
				],
				image: OG_IMAGE
			},
			{
				'@type': 'SoftwareSourceCode',
				'@id': '/#firmware',
				name: 'SpotPear ESP32-S3-AI-1.54-MUMA 的 Lyrebird 韌體',
				description:
					'包含 float32 Mindlin–Laje 鳥鳴模型和完整 Lyrebird 參數庫的 ESP32-S3 韌體。',
				codeRepository: REPO_URL,
				programmingLanguage: ['C++', 'Python', 'TypeScript'],
				runtimePlatform: ['ESP32-S3', 'Arduino', 'Arduino_GFX', 'ES8311'],
				author: { '@id': '/#artist' },
				isBasedOn: PARENT_PROJECT.url,
				license: LICENCE.url
			}
		]
	});
}
