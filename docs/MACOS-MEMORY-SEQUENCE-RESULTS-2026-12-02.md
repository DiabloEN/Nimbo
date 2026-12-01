# Memory full-window A/B — 2026-12-02

Все пять прогонов завершились: каждый 3 passed, 0 failed, 0 skipped. Проверены stock5, patched5, cleanup1 для каждого варианта и реальный YouTube1. Реальный профиль/приложение не использовались.

## Методика

Один DesktopWindow1150×780, RetinaDPR2, видимый/экспонированный native backing (1px окна на краю экрана). Синтетический отдельный Go/LiveKit server и профиль; настоящие message rows, authenticated file GET/cache, VideoAttachment/AudioAttachment/LinkCard handlers. Physicalcamera720p уже имела разрешение. MallocNanoZone и MallocStackLogging unset; Nanozone подтверждена vmmap; heap purge не применялся. Кадры камеры/скриншоты не сохранялись.

Во всех сериях один Mach-O UUID `B363DA40-45E6-320D-87DF-9A8FDC83C036`. Между stock/patched менялся только Cocoa plugin. Подпись/HTMLfixture с новым локальным портом изменяют fileSHA, но UUID executable сохраняется. Кандидат и установленный QA Cocoa имеют одинаковый Mach-O UUID (см. JSON identities). Autorelease scope закрывается после каждого native action до pause samples. Vmmap синхронизирован acknowledgement, однако продолжающиеся UI paints способны временно добавлять backing buffer примерно13.7MiB.

## Paused-with-cards: основные пять циклов

После каждого цикла завершён call, открыт text channel, локальные video/audio и online player на паузе. Остались только статичные previews≈2.01MiB. В таблице сырые task_vm_info physical footprint, MiB. Значения не отобраны по минимуму.

| Цикл | Stock5s | Patched5s | Stock30s | Patched30s |
|---|---:|---:|---:|---:|
| 1 | 105.08 | 90.39 | 104.10 | 75.66 |
| 2 | 103.72 | 77.05 | — | — |
| 3 | 103.83 | 77.77 | — | — |
| 4 | 104.19 | 78.21 | — | — |
| 5 | 104.05 | 78.83 | 103.83 | 92.35 |

Между повторными циклами устойчивого неограниченного роста не видно; это ограниченная серия из5повторов, а не доказательство отсутствия всех утечек. На финальном patched30s IOSurface dirty27.4MiB (два backing буфера); на quiet cleanup13.7MiB (один), поэтому 92.35MiB и 76.22MiB относятся к разным состояниям backing store.

## Отдельная quiet-channel cleanup

После одного полного цикла возврат в исходный тихий voice channel **без join**, удаление media cards и ожидание30s. Media, cards, players, sinks, WebKit counters и retained preview images отсутствуют.

| Показатель | Stock | Patched |
|---|---:|---:|
| Cold baseline,MiB | 65.38 | 38.17 |
| Loaded media,MiB | 74.94 | 51.38 |
| Quiet channel30s,MiB | 103.05 | 76.22 |
| IOSurface dirty,MiB | 41.2 | 13.7 |
| Live malloc,MiB | 19.8 | 19.7 |
| Malloc dirty,MiB | 45.4 | 46.0 |
| Allocator fragmentation/unused dirty,MiB | 25.6 | 26.3 |

Quiet-channel улучшение **26.83MiB**, соответствует освобождению двух Retina backing surfaces (~27.5MiB). Live malloc между вариантами практически одинаков. При этом возвращения к холодному расходу нет: patched38.17→76.22MiB после полного использования. Счётчики C++/native объектов=0 не отменяют этого остатка. В остатке есть live allocations системных библиотек/кэшей и retained allocator pages; эти измерения не доказывают, что каждая из них необходима или освобождена. Пользовательский прирост+70MiB в данной актуальной сборке полностью не воспроизведён.

## Реальный YouTube

Использован штатный player HTML и публичный YouTube ID umogLehRxgc. Проверка ждала **YoutubeVideoIsPlaying**, а не просто видимого iframe/ready. Выполнена настоящая pauseVideo команда, получены pause callback и still image; затем удаление карты и quiet cleanup. Прогон PASS. Quiet channel30s **88.66MiB**, после разрушения окна73.99MiB. Это отдельный сетевой прогон, не часть локального HTML A/B.

Отдельные WebKit services не приписывались QA без достоверной публичной атрибуции. main-process physical footprint не является общей памятью приложения с WebKit children; произвольные чужие WebKit PID не суммировались.

## Артефакты

Полные run metadata, samples, vmmap summaries и plugin identities: `artifacts/mac-memory-sequence-results.json`. Исходные результаты: `artifacts/mac-memory-sequence-{stock-resumed,patched-resumed,cleanup-stock,cleanup-patched,youtube-patched}/`. Предыдущие watchdog/user-stop artifacts сохранены отдельно и не считаются успешными сериями.

Проверки исходников: Ruff format/check и py_compile; Objective-C++ helpers прошли clang syntax check. Все QA процессы и disposable servers завершились после прогонов.
