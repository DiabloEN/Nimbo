# Владельцы остатка памяти — 2026-12-02

Продолжение full-window regression. Цель: отделить живые выделения от свободных страниц allocator после камеры, локального видео, аудио и online playback. Счётчик `0 players` сам по себе не считается доказательством отсутствия утечки.

## Методика и артефакты

Три отдельных процесса с `MallocStackLogging=1`, системным Nano allocator (без `MallocNanoZone` override), одним DesktopWindow 1150×780 DPR2 и временным профилем. Последовательные `heap --noContent --showSizes`, `malloc_history -allBySize` и `vmmap`; heap contents/кадры пользователя не сохранялись. Последовательность использует настоящие обработчики карточек, локальный H.264 online fixture и физическую камеру с уже выданным разрешением. Blur в этих трёх owner probes выключен.

- `artifacts/mac-memory-owners`: полная последовательность camera→video→audio→online, 3 passed.
- `artifacts/mac-memory-owners-local`: только video→audio, 3 passed.
- `artifacts/mac-memory-owners-camera`: только camera, 3 passed.
- `artifacts/mac-memory-owners-summary.json`: provenance, UUID/hash, все live heap class/binary totals.
- `regions-analysis.json` в двух отдельных probes: привязка всех live heap addresses к malloc regions. Анализ воспроизводит `windows-client/scripts/analyze-macos-heap.py`.

Все probes сначала открывают одинаковый канал с тремя карточками: загрузка poster сама запускает декодирование. Поэтому camera-only обозначает отсутствие дальнейшего video/audio/online playback, а не отсутствие multimedia framework при старте. В каждом процессе конечный тихий канал тот же, что и при cold baseline, без карточек/вызова.

MSL добавляет десятки/сотни MiB Performance tool data и меняет тайминги: raw physical footprint этих probes нельзя выдавать за обычный расход приложения. Основные uninstrumented full-window результаты остаются в предыдущем отчёте. Vmmap/heap snapshots последовательные, не атомарные. `malloc_history -allBySize` показывает текущие live allocations, но включает virtual thread stacks и VM reservations: они не приравниваются к dirty physical memory.

## Что осталось после 30 секунд

Размеры MiB. В отдельных probes точные heap address totals сопоставлены с `vmmap -w` регионами; full использует округлённую MALLOC ZONE таблицу vmmap.

| Probe | Baseline live | Final live | Baseline malloc dirty+swap | Final malloc dirty+swap | Final dirty+swap − live |
|---|---:|---:|---:|---:|---:|
| Video + audio | 10.97 | 13.34 | 14.19 | 23.80 | 10.46 |
| Camera | 11.32 | 17.72 | 15.50 | 39.52 | 21.80 |
| Full | 11.4 | 19.3 | 15.2 | 40.0 | 20.6 |

Camera заметно увеличивает allocator high-water mark и количество малых системных объектов. Самый большой временный live heap после camera-off: Espresso около4.88MiB, MIL3.84, Foundation3.22 сверх baseline. К quiet stage большая часть освобождена. На паузе локального audio live heap в full probe снизился с19.30 до19.27MiB; большой новый audio buffer не остался.

Остаток full live heap примерно8MiB распределён между множеством владельцев:

| Владелец / стек | Приблизительный прирост MiB |
|---|---:|
| Qt HarfBuzz `_hb_qt_reference_table` — GDEF/GPOS таблицы шрифтов | 1.29 |
| Swift runtime metadata | 0.63 |
| WebKit→collectScreenProperties→CGLQueryRendererInfo→GLDDevice | 0.53 |
| Qt QImage data: glyph atlas, pixmap/icon caches | 0.45 |
| Metal `MTLLibraryDataWithArchive::parseArchiveSync` | 0.45 |
| CFString, разные системные конфигурации | 0.42 |
| VFX type registry | 0.25 |
| `livekit_ffi_initialize`, runtime singleton | 0.24 |

Дополнительно 0.28MiB `soundCheckPhrase` создаётся только synthetic audio режимом QA, в обычном пользовательском звонке этот static не инициализируется. Его нельзя считать пользовательской утечкой.

Отдельно от malloc остаётся около1.98MiB IOAccelerator shader allocations со стеками AGX::Compiler::compileProgram→AGX::Heap→IOGPUResourceCreate. Это compiled GPU programs, не сохранённые camera frames. Quiet30s IOSurface возвращается к13.7MiB backing store одного Retina окна. Отдельные ранние samples могут видеть второй backing buffer ещё13.7MiB во время paint; не выбираем минимальное значение в качестве «исправления».

## Почему свободная память ещё dirty

Разбор live addresses показывает смешанные регионы, а не потерянный38MiB video allocation. После camera:

| Регион | Live MiB | Dirty+swap − live MiB | Примеры оставшихся владельцев |
|---|---:|---:|---|
| SMALL | 3.51 | 4.15 | Qt icons/style rules, Swift metadata |
| SMALL | 1.57 | 3.40 | Swift metadata, Qt images/styles |
| SMALL | 1.51 | 2.37 | Styles, icons, HarfBuzz |
| NANO | 5.23 | 4.16 | CFString, Metal shader archive, ObjC class metadata |
| MEDIUM empty | 0 | 1.55 | Живых allocations нет |

После video+audio существуют полностью пустые MEDIUM regions с dirty1.23,1.02 и0.80MiB. В крупнейшем SMALL region live3.77MiB сосуществует со свободными dirty1.32MiB. Разность dirty−live не означает, что каждый свободный байт можно отдельно вернуть ОС: живые блоки и свободные места делят страницы. Не применялись private cache clear, `dlclose` системных frameworks или завершение чужих сервисов.

## Отдельный эксперимент возврата свободных страниц

Выполняется отдельно от owner/control runs, только по `--allocator-relief-experiment`, после полного teardown и quiet30s. Используется публичный `malloc_zone_pressure_relief(malloc_default_zone(),0)`; измеряются returned bytes, время, live malloc statistics и footprint непосредственно до/после. Это не исправление утечки и не доказательство корректного освобождения: доказательства owners/lifetime выше сняты до него. Первый uninstrumented full sequence `artifacts/mac-memory-allocator-relief` завершился3passed. Default-zone вызов вернул0 bytes за916ns. Сразу до/после live blocks164942→164942; live bytes23971712→23971712; physical footprint92376832→92376832. При Nano allocator default-zone вариант не дал экономии. Различие раннего quiet sample74.36MiB и непосредственного before-call88.10MiB объясняется ещё одним Retina backing buffer во время обработки events; сам вызов footprint не изменил.


All-zones вариант `artifacts/mac-memory-allocator-relief-all` завершился3passed: `malloc_zone_pressure_relief(nullptr,0)` занял11.398ms; непосредственный footprint90.113→73.535MiB (−16.578MiB), `size_in_use`24730544→24730544. Return value49152bytes не отражает полное изменение resident/dirty pages, поэтому считаем экономию по task_vm_info/vmmap отдельно. Доставленный первый кадр/позиция>100ms локального video после повторного нажатия:218ms до,216ms после; replay завершился штатно.

Независимый vmmap: malloc dirty46.2→29.5MiB при live19.7→19.7MiB; основная экономия в MallocHelperZone dirty35.1→18.3MiB. Фоновая работа между snapshots даёт небольшой count drift106499→106459. `malloc_zone_statistics(nullptr)` вернул другой абсолютный blocks counter171778→156222 при строго одинаковых live bytes. Поэтому его blocks counter не принимается за точный enumerate-live результат; причина расхождения конкретного zone callback не доказана. [Apple implementation](https://github.com/apple-oss-distributions/libmalloc/blob/main/src/malloc.c) суммирует introspection callbacks всех zones; [public API contract](https://github.com/apple-oss-distributions/libmalloc/blob/main/include/malloc/malloc.h) разрешает nullptr для всех zones. После1/5s physical59.80/59.64MiB включает также естественное исчезновение второго backing buffer; эти30MiB нельзя целиком приписать allocator optimization.

Эксперимент подтверждает возможность вернуть уже свободные страницы, не заменяя исправления владения и отдельную проблему Networking processes. Это только диагностический код; production lifecycle optimization добавляется и проверяется отдельно.

В этом отдельном прогоне добавлена надёжная атрибуция WebKit сервисов: private `responsibility_get_pid_responsible_for_pid` используется только диагностическим Python runner, не production. Online local H.264: GPU35.5MiB/WebContent13.7MiB/Networking5153KiB. На pause1s WebContent уже завершён; GPU12.1MiB и Networking5137KiB. На pause5s и quiet30s остаются GPU11.6MiB и Networking5137KiB; их memory не включена в основной процесс. Чужие WebKit процессы отфильтрованы по responsible QA PID. Анализ их lifecycle ведётся отдельно; local fixture не подменяет реальный YouTube.


## Физическая камера с temporal blur

`artifacts/mac-camera-temporal-blur`: normal run, MallocStackLogging и MallocNanoZone unset, 3 passed. Пять on/off циклов FaceTime HD, формат1280×720@30. Кадры не сохранялись, native Portrait enabled/active=false. Проверялись FPS и освобождение ресурсов; визуальная оценка волос/лица не подменяется этими метриками.

| Цикл | Cadence, fps | On MiB | Off MiB |
|---|---:|---:|---:|
| 1 | 31.00 | 214.57 | 95.05 |
| 2 | 30.60 | 186.10 | 94.30 |
| 3 | 29.95 | 185.71 | 97.43 |
| 4 | 30.24 | 182.38 | 94.21 |
| 5 | 30.63 | 183.35 | 97.96 |

Cadence измерена по доставленным local frames на коротком интервале около1с, поэтому слегка превышающие30 значения возможны из-за очереди событий. При каждом off: captures/effects/encoderQueues/queuedVideoFrames=0. Внутри звонка videoSources=1 намеренно сохраняется muted sender для совместимости; после leave mediaSession=false и frames=0. Throughput не деградировал по циклам. Через30с после leave footprint79.33MiB, после destruction79.21MiB. Здесь нет принудительного возврата allocator pages; residual system/allocator memory разобрана отдельно выше.
