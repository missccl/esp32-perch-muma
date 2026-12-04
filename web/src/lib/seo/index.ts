import { env } from '$env/dynamic/public';

// Set by the GitHub Pages workflow (origin plus /<repo>). Empty for local preview.
export const SITE_URL = (env.PUBLIC_SITE_URL || '').replace(/\/$/, '');
export const CANONICAL_URL = SITE_URL;
export const SITE_NAME = 'Lyrebird SpotPear 1.54 版';
export const SITE_TITLE = 'Lyrebird SpotPear 1.54 — 从浏览器烧录的小鸟雷达';
export const SITE_LOCALE = 'zh_CN';

export const SITE_DESCRIPTION =
    '适用于 SpotPear ESP32-S3-AI-1.54-MUMA 的小鸟雷达。' +
    '设备通过鸟类鸣管物理模型实时合成 2423 种鸟类、12724 个音节，' +
    '并用两颗按键完成听声识鸟。连接开发板，即可通过 Web Serial 从此页面烧录。';

export const SITE_KEYWORDS =
    'Lyrebird, PERCH, 小鸟雷达, 鸟鸣合成, 鸟类鸣管模型, Mindlin-Laje 振荡器, 物理建模合成, ' +
    '生物声学, SpotPear, ESP32-S3-AI-1.54-MUMA, ESP32-S3, ST7789, ES8311, ' +
    'Web Serial, 固件烧录, PlatformIO, 生成音频, 嵌入式音频, DSP, 创意编程, ' +
    '媒体艺术, Shahab Nedaei, variable.gallery';

export const ARTIST = {
    name: 'Shahab Nedaei',
    url: 'https://shahabnedaei.variable.gallery',
    sameAs: ['https://github.com/sha5b']
};

export const PARENT_PROJECT = {
    name: 'Lyrebird 浏览器版',
    url: 'https://lyrebird.variable.gallery'
};

export const REPO_URL = 'https://github.com/sha5b/M5Stack-Lyrebird';

export const LICENCE = {
    name: 'CC BY-NC-SA 4.0',
    url: 'https://creativecommons.org/licenses/by-nc-sa/4.0/'
};

export const OG_IMAGE = SITE_URL ? `${SITE_URL}/og-card.png` : '/og-card.png';
export const OG_IMAGE_WIDTH = 1200;
export const OG_IMAGE_HEIGHT = 630;
export const OG_IMAGE_ALT = 'Lyrebird 标志及设备端合成的 2423 种鸟类、12724 个音节与 2442 首鸣唱。';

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
                inLanguage: 'zh-CN',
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
                operatingSystem: '支持 Web Serial 的 Chrome、Edge 或 Opera 浏览器',
                browserRequirements: '需要支持 Web Serial API',
                isAccessibleForFree: true,
                isPartOf: { '@id': '/#website' },
                author: { '@id': '/#artist' },
                isBasedOn: PARENT_PROJECT.url,
                about: { '@id': '/#firmware' },
                featureList: [
                    '通过 Web Serial 烧录 SpotPear ESP32-S3-AI-1.54-MUMA',
                    '写入前检查芯片，仅允许匹配的 ESP32-S3 固件',
                    '无需音频样本，设备端实时合成 2423 种鸟类'
                ],
                image: OG_IMAGE
            },
            {
                '@type': 'SoftwareSourceCode',
                '@id': '/#firmware',
                name: 'SpotPear ESP32-S3-AI-1.54-MUMA 的 Lyrebird 固件',
                description:
                    '包含 float32 Mindlin–Laje 鸟鸣模型和完整 Lyrebird 参数库的 ESP32-S3 固件。',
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
