# BL3 Upscaler 0.9.5-test1

[English](README.md) · [Русский](README_RU.md)

Мод добавляет в Borderlands 3 поддержку NVIDIA DLSS, DLAA и AMD FSR. Нажмите **F9**, чтобы сменить апскейлер, режим качества или пресет DLSS прямо во время игры.

Версию 0.9.4 я проверил на GeForce RTX 5070 Ti. Пока мод не протестирован на Radeon, он останется в бете.

## Установка

1. Закройте игру и скопируйте `X3DAudio1_7.dll` из архива в `Borderlands 3\OakGame\Binaries\Win64` рядом с `Borderlands3.exe`.
2. Отключите сглаживание в настройках графики. Если игра работает на DirectX 11, выберите **DirectX 12** и перезапустите игру.
3. Нажмите **F9**, выберите апскейлер и включите **Enabled**.

## Управление

| Клавиша | Действие |
| --- | --- |
| F9 или Insert | Открыть или закрыть меню |
| F8 | Включить или выключить апскейлер |
| F7 | Следующий режим качества |
| F10 | Следующий пресет DLSS |
| F6 | Показать или скрыть FPS |

Клавиши можно переназначить во вкладке **Hotkeys**. В **Settings** можно выбрать положение счётчика FPS и оставить его на экране при закрытом меню.

## Поддержка видеокарт

На GeForce RTX рекомендую **DLSS**. На Radeon выберите **FSR (Automatic)**. Мод включит FSR 4, если он доступен, или FSR 3.1.6 в остальных случаях.

FSR 4 Full на RTX работает в экспериментальном режиме и требует Shader Model 6.6. Для FSR 3.1.6 нужен Shader Model 6.2.

| Видеокарта | Архитектура | DLSS / DLAA | FSR 3.1.6 | FSR 4.1.2 |
| --- | --- | --- | --- | --- |
| GeForce GTX 10 | Pascal | — | Да | — |
| GeForce GTX 16 | Turing | — | Да | — |
| GeForce RTX 20 | Turing | Да | Да | Экспериментально |
| GeForce RTX 30 | Ampere | Да | Да | Экспериментально |
| GeForce RTX 40 | Ada Lovelace | Да | Да | Экспериментально |
| GeForce RTX 50 | Blackwell | Да | Да | Экспериментально |
| Radeon RX 500 | Polaris | — | Да | — |
| Radeon RX Vega | Vega | — | Да | — |
| Radeon RX 5000 | RDNA | — | Да | — |
| Radeon RX 6000 | RDNA 2 | — | Резерв | Авто |
| Radeon RX 7000 | RDNA 3 | — | Резерв | Авто |
| Radeon RX 9000 | RDNA 4 | — | Резерв | Авто |

[NVIDIA DLSS](https://www.nvidia.com/en-us/geforce/technologies/dlss/) · [AMD FSR](https://gpuopen.com/amd-fsr-upscaling/)

## Если нашли ошибку

Укажите видеокарту, разрешение, апскейлер и режим качества. Приложите `Win64\BL3Upscaler.log` и укажите местное время сбоя. Журнал сохраняет последние события между запусками игры. Размер ограничен 256 КиБ.

## Удаление

Закройте игру и удалите из `Win64` файл `X3DAudio1_7.dll` и папку `BL3Upscaler-runtime`. Чтобы удалить также настройки, кэш и журнал, удалите `BL3Upscaler.ini`, `BL3Upscaler-cache` и `BL3Upscaler.log`.

## Разработка

**Программирование** — OpenAI Codex и DeepSeek

**Дизайн, тестирование и контроль качества** — Last1SiN

**[MinHook](https://github.com/TsudaKageyu/minhook)** — Tsuda Kageyu

**[HDE64](https://github.com/TsudaKageyu/minhook/tree/master/src/hde)** — Vyacheslav Patkov

## Лицензия

[GNU GPLv3](LICENSE) · [Дополнительные условия](ADDITIONAL_TERMS.md) · [Лицензии сторонних компонентов](LICENSES/)

This software contains source code provided by NVIDIA Corporation.
