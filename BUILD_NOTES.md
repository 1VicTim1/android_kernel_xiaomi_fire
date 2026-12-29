# Redmi 12 4G (fire) — монолитная сборка arm64

## Исходники и изменения

* MoonL1ght-Team/android_kernel_xiaomi_fire, 6.12, f4c3516091bc. Встроенные драйверы в drivers/mtk-vendor, общий ASoC в sound/soc. В исходной ветке у vendor AFE были только заголовки. Переход на GKI и упаковка boot.img не входят в работу.
* Ветка 6.6, aca535f05523. Android Common Kernel с общим MT6358 и AFE. В этом checkout нет машинного драйвера MT6768, AW87xxx и SIPA. В 6.12 сохранены изменения DMIC из нового ядра.
* GitLab gadgetn1k/android-kernel-xiaomi-fire-6-12, db83cdd46e72. Аудиоисточники перенесены выборочно. Проверены патчи 00594ec9 (AFE, усилители, питание LOL, DACR), d1cf0094 (Idle выбирает ACC, ADC L/R), 0c772df8 (состояние ACCDET до EV_SW и идентификатор платформы).
* FIRE_MTK_SOUND выбирает MT6358, общую часть MediaTek и BTCVSD. Для fire вместо двух стандартных объектов FE подключены vendor-реализации. Компоненты MT6768, AW87xxx, SIPA/SIA8152S и ACCDET входят в ядро. Регулятор reg-vaud28 имеет резервное имя Avdd, ошибки отложенного probe передаются вызывающему коду.
* GitLab fire_stubs.c не переносился. PCM использует managed buffers ALSA и ограничения FE startup. Для сценариев AAudio DL3/VUL mmap-файл выдаётся процессу, настроившему PCM, и удерживает отдельный буфер после hw_free. Это mmap ABI, не экспорт ION или DMA-BUF. Совместимость с конкретной HAL требует проверки.
* ACCDET опрашивает PMIC через каждые 200 мс. Переключение подтверждается тремя одинаковыми показаниями. Совместимые ioctl из GitLab не реализуют декодирование кнопок гарнитуры.

## Повторение на Debian 13 amd64

В каталоге ядра с применёнными коммитами, с Git, Python 3, Perl и базовыми средствами сборки хоста. Для установки с административными правами используйте bash fire-codex.sh setup. В облачной машине без sudo использована распаковка подписанных пакетов Debian в локальный префикс. Подготовленный префикс /workspace/tools можно использовать повторно.

```bash
# Один раз на новой облачной машине без sudo
bash fire-host.sh
# Для каждой оболочки с локальным префиксом
source ./fire-host.sh
export OUT=/workspace/out JOBS=4
bash fire-codex.sh config
bash fire-codex.sh audio
bash fire-codex.sh image
```

Тестовый хост имеет 4 CPU и 32 ГиБ RAM. Clang/LLD 19.1.7, rustc и rust-src 1.85.1, bindgen 0.71.1. Android указывает r536225 и 1.82.0.p2. Использованы пакеты Debian, не проверялась побитовая идентичность Android prebuilts. Для gendwarfksyms нужен libdw-dev, для BTF нужны libelf-dev и pahole. Для bison при локальной установке нужны M4 и BISON_PKGDATADIR.

Скрипт объединяет arch/arm64/configs/gki_defconfig и fire_6_12.fragment, затем запускает rustavailable и olddefconfig. Запрос сохранён в OUT/requested.config, результат в OUT/.config, отличия в OUT/config.diff. Не задавайте BASE_CONFIG и EXTRA_FRAGMENT для штатной сборки.

## Проверки

Два запуска olddefconfig дали одинаковые .config. Встроены ARM64, ARCH_MEDIATEK, RUST, CFI_CLANG, COMMON_CLK_MT6768_AUDIOSYS, MFD_MT6397, REGULATOR_MT6358, SND_SOC, FIRE_MTK_SOUND, SND_SOC_MEDIATEK, SND_SOC_MTK_BTCVSD, SND_SOC_MT6768, SND_SOC_MT6768_MT6358, SND_SOC_MT6358, SND_SOC_AW87XXX, SND_SOC_SIA8152S. DEBUG_INFO_BTF и WERROR сохранены.

## Проверка на аппарате

Прошивка не выполнялась. Нужны штатное DT/DTBO, vendor HAL, политики доступа и соответствующая ревизии усилителя прошивка sipa.bin или aw87xxx_acf.bin. Оба драйвера могут сопоставляться с si,sia81xx-i2c. Сверить реально привязанный драйвер и ID микросхемы.

1. На уже запущенной тестовой сборке проверить uname -a, /proc/asound/cards, /proc/asound/pcm, tinymix, dmesg с фильтром mt6768|mt6358|asoc|sipa|aw87|accdet|defer. Проверить DT mediatek,mt6768-mt6358-sound, phandle платформы, медиа-кодек, BTCVSD и si,sia81xx-aux-devs. Записать ошибки firmware, питания, отсутствующих DAI и маршрутов.
2. Начать с малой громкости. Через Android проиграть левый и правый каналы, музыку и вызов. Сверить DACR → LOL Mux → LOL Buffer → LINEOUT L, состояние внешнего усилителя и разговорный динамик. Проверить отсутствие щелчков и выключение питания после остановки.
3. Записать и прослушать основной и дополнительный микрофоны в диктофоне, камере и на громкой связи. Проверить уровни обоих ADC, тишину, перегрузку и одновременную запись с воспроизведением.
4. Вставить TRS, затем TRRS, извлечь каждую гарнитуру. Сравнить getevent -lt, /sys/class/switch/h2w/state, /sys/bus/platform/drivers/pmic-codec-accdet/state и dumpsys media.audio_policy. Ожидаемые состояния драйвера 0 без штекера, 1 с микрофоном, 2 без микрофона. Проверить микрофон гарнитуры и возврат звука на динамик.
5. Проверить AAudio MMAP через тест Oboe в обоих направлениях, повторное открытие и закрытие, счётчик fd процесса HAL и отсутствие XRUN. Отдельно проверить Bluetooth SCO, suspend/resume и повторное подключение гарнитуры. Сохранить dmesg и logcat при сбое.

## Итог сборки 9887bd6d3a63

Первый полный запуск остановился на неопределённом font_vga_8x16 в mtk_drm_fbconsole.c. Добавлен CONFIG_FONT_8x16=y в fire_6_12.fragment. CONFIG_FONT_TER16x32=y сохранён. Других изменений для экрана нет.

Повторная сборка fire-codex.sh image завершилась с кодом 0. Версия 6.12.93-4k-g9887bd6d3a63. В .vmlinux.objs присутствует 31 объект drivers/mtk-vendor/sound. System.map подтверждает MT6768 AFE, machine, MT6358, mt_lo_event, mt_mic_type_event, AW87xxx, SIPA, ACCDET, MMAP и обе функции инициализации прерываний PMIC. Встречались предупреждения существующих vendor-драйверов и сообщения BTF о нескольких идентификаторах типов. Не менялись настройки контроля ошибок.

Вторая установка через fire-host.sh в пустой /workspace/host-test и запуск audio в /workspace/host-validation успешны. Конфигурация побайтово совпала с /workspace/out/.config. Сборка отдельных модулей не запускалась. Аппаратное поведение остаётся непроверенным.

* /workspace/out/arch/arm64/boot/Image.lz4
* SHA-256 eb02d1a403ef49b63a71d6acf01b7159ce0e4cc2413ced60d08dd4256cf2ae9e
* lz4 -t успешно. Распакованные 73 349 632 байта совпадают с Image по cmp.
* Последующий коммит с результатами меняет только этот документ. При пересборке изменятся версия из git, отметка времени и автоматически создаваемый ключ подписи.

## Отдельная ветка GKI для Android 16

База драйверов — fire-audio-6.12, 8bef37740. Восстановление по тексту патча, с новой историей коммитов. Стандартная цель kernel_aarch64 больше не подмешивает fire_6_12.fragment. Для монолитной сборки по-прежнему нужны оба файла из раздела выше. Драйверы копируются из fire в отдельный каталог. Не используйте дерево fire как замену чистому common.

### Проверка через Kbuild

Проверенный исходный код Google — android16-6.12.93_r00, 57041e4a7e52342473871000827584f966d8cbd3, страницы 4 КиБ. Хост Debian 13, Clang/LLD и llvm-nm 19.1.7, rustc и rust-src 1.85.1, bindgen 0.71.1, libclang, libelf-dev, libdw-dev, libssl-dev, pahole, flex, bison, m4, bc, make, kmod, Python 3. После olddefconfig включены RUST, CFI_CLANG, WERROR, MODVERSIONS, EXTENDED_MODVERSIONS и DEBUG_INFO_BTF. Фрагмент телефона здесь не используется.

```bash
# Начните в каталоге, содержащем fire. Укажите в PATH LLVM без суффиксов версий.
git clone --depth 1 -b android16-6.12.93_r00 https://android.googlesource.com/kernel/common ack
export ARCH=arm64 LLVM=1
out="$PWD/gki"
make -C ack O="$out" gki_defconfig
make -C ack O="$out" rustavailable olddefconfig
make -C ack O="$out" -j3 modules_prepare
JOBS=3 fire/fire-gki/build.sh "$out" "$PWD/fire-objects" --objects
# Для финальной линковки нужны версии символов именно этой сборки.
make -C ack O="$out" -j3 vmlinux modules
JOBS=3 fire/fire-gki/build.sh "$out" "$PWD/fire-ko"
fire/fire-gki/check-kmi.py ack fire-ko --abi ack/gki/aarch64/abi.stg
```

Используйте пустые каталоги для каждой проверки. Режим --objects читает modules.order, исключает определяемый modpost символ __this_module, проверяет повторные экспорты и циклы. Объекты 52 модулей прошли modules_check и проверку по 10 449 именам этого тега. Неизвестных символов нет. Проверка имён не подтверждает совпадение CRC. Для конкретного выпуска добавьте --raw путь/abi_symbollist.raw и --abi путь/abi.stg от одной и той же сборки. Проверка инструмента на Google 6lowpan.ko из сборки 13257114 (6.12.18) дала 0 расхождений из 29 с её ABI и 11 расхождений с ABI 6.12.93. Эти результаты относятся только к контрольному модулю.

### Bazel и Kleaf

В отдельном рабочем каталоге Android используйте манифест https://android.googlesource.com/kernel/manifest, ветку common-android16-6.12 и совместимую ревизию common. Для повторения проверки выше закрепите common на 57041e4a7e52. Для этого тега Google указывает Clang r536225 и Rust 1.82.0.p2. Нужен полный набор prebuilts из манифеста. В каталоге с исходниками fire выполните следующие команды.

```bash
fire-gki/kleaf.sh /path/to/android-kernel query
fire-gki/kleaf.sh /path/to/android-kernel build --jobs=3
```

Проверено разрешение цели //fire_modules:fire_modules через tools/bazel query (Bazel 8.0.0, kernel/build 72896261a161). Список выходов генерируется из obj-m. Цель kernel_module использует //common:kernel_aarch64. Полная сборка Kleaf пока не подтверждена.

### Границы проверки

* Добавлены RTC, клавиши PMIC, eFuse, SPI, T-PHY, MUSB в режиме USB-устройства с PIO и generic PHY. Проверить пробуждение по кнопке, RTC, подключение USB, ADB, отключение и повторное подключение кабеля.
* Драйвер зарядки публикует согласованный снимок показаний. В обычной сборке отсутствует вызов regmap_bulk_read для отладочного дампа 21 регистра, при DEBUG вызов сохранён. USB уведомляет о смене состояния. Проверить uevent и ток покоя с кабелем и без него, затем сравнить с монолитным ядром при одинаковой нагрузке и температуре.
* GPU HAL и управление частотами не заменяют графический драйвер Mali. В модуле читается запрограммированная частота PLL. До запуска проверить DT и выбор AP вместо незавершённого пути GPUEB. Измерить частоты CPU и GPU, нагрев и время кадра под длительной нагрузкой. Таблицы частот и напряжений не менялись.
* Требуются проверка DTB/DTBO конкретного устройства, ранняя загрузка модулей из vendor_boot, упаковка vendor_dlkm, графика, дисплей и остальные подсистемы. Это промежуточный набор драйверов, готовность к загрузке на телефоне не установлена. Прошивка не выполнялась.
