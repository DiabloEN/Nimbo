# Финальная проверка пяти полных media cycles — 2026-12-02

Результат: **3 passed, 0 failed, 0 skipped**. Все пять циклов камеры, local video, audio и реального YouTube завершились. Все 13 итоговых проверок в summary.json прошли.

## Условия

Один DesktopWindow 1150×780, DPR2 с обычным native backing, 1 px окна остаётся на экране. Отдельный временный профиль, локальные API/LiveKit серверы; **реальный публичный YouTube**, физическая камера с уже выданным разрешением и включённым temporal blur, настоящие local VideoAttachment/AudioAttachment handlers. Кадры/скриншоты не сохранялись. MallocStackLogging и MallocNanoZone unset. Production allocator reclamation включена явно, поэтому эта серия проверяет итоговое поведение, а не доказывает отсутствие живых утечек уменьшением footprint. Независимый анализ owners до reclamation — в MACOS-MEMORY-OWNERS-2026-12-02.md.

Артефакты: `artifacts/mac-memory-final-real-youtube/{run.json,memory.jsonl,webkit-processes.jsonl,summary.json,tests.txt,vmmap-*.txt}`. `run.json` содержит UUID/hash executable и plugins. Полный JSON содержит все сырые samples, а не только минимальные значения.

## После каждого полного цикла

Карточки остаются в канале, всё медиа на паузе. Размеры основного процесса MiB; внешний WebKit считается отдельно.

| Цикл | Online pause1s | Pause5s | Pause30s | Camera active fps | Networking PID |
|---|---:|---:|---:|---:|---|
| 1 | 77.33 | 63.32 | 62.38 | 30.23 | 27193 |
| 2 | 77.50 | 77.46 | — | 29.81 | 27193 |
| 3 | 77.35 | 63.64 | — | 29.69 | 27193 |
| 4 | 77.32 | 77.25 | — | 29.79 | 27193 |
| 5 | 77.19 | 63.33 | 63.11 | 29.76 | 27193 |

## Сырые точки первого и пятого циклов

Camera pause происходит внутри продолжающегося звонка; video/audio/online stages — после выхода из звонка. Это разные состояния, их нельзя напрямую сравнивать как равные idle baselines.

| Этап | Цикл | Pause1s | Pause5s | Pause30s |
|---|---:|---:|---:|---:|
| sequence-camera | 1 | 94.69 | 91.03 | 77.22 |
| sequence-camera | 5 | 82.38 | 77.91 | 77.64 |
| sequence-local-video | 1 | 77.71 | 62.14 | 75.19 |
| sequence-local-video | 5 | 79.02 | 77.41 | 76.79 |
| sequence-local-audio | 1 | 75.21 | 61.25 | 61.22 |
| sequence-local-audio | 5 | 76.74 | 62.97 | 76.66 |

## Итоговый тихий канал

Cold baseline: 38.21 MiB. Quiet1/5/30s: 76.44 / 76.39 / 62.66 MiB.
Максимальная измеренная reclamation: 14.351 ms.


Основной процесс не вернулся к cold baseline: остаётся **24.45 MiB прогрева**, разобранного по реальным owners/allocator regions в отдельном отчёте. Это не скрывается под утверждением «всё освобождено». Между первым и пятым полными циклами остаток не нарастает: online pause30s 62.38→63.11 MiB. Отдельные точки отличаются примерно на13.7 MiB — размер второго Retina backing buffer. Там, где есть vmmap, он виден непосредственно; для остальных точек это объяснение вариации, не подмена сырых значений выбранным минимумом.

В исходном и итоговом тихом канале по159 owned widgets. В paused channel после каждого цикла по188 widgets. Финально: attachmentCards/mediaPlayers/videoSinks/audioBufferOutputs/videoFrames=0, retainedAttachmentImageBytes=0, retainedLinkPixmapBytes=0, mediaSession=false. Внутри продолжающегося звонка после camera-off сохраняется один намеренно muted VideoSource; capture/effect/encoder queue уже освобождены. После leave MediaSession уничтожена. Preview metadata cache1KiB; diskMediaCacheBytes4,898,973 относится к тестовым файлам на диске, не к занятой RAM.

Final vmmap: live malloc20.1 MiB, malloc dirty30.5 MiB, difference10.4 MiB; IOSurface dirty13.7 MiB, IOAccelerator graphics2160KiB. Изменённый цикл не создаёт лишние widgets/media objects. Рабочие системные кэши шрифтов/Metal/Swift и частично занятые malloc pages сохраняются, как описано в owner report. Зафиксирована31 reclamation operation, максимум14.351 ms; в финальном quiet5→30s счётчик не менялся, периодического purging нет.

## Внешние процессы WebKit

Диагностическая атрибуция проверяет responsible PID тестового приложения; чужие процессы не суммируются. Основной процесс и child footprint показаны раздельно. Один ephemeral app-session datastore остаётся жив до выхода из приложения.

| Цикл, pause5s | WebContent count | Networking count/PID | Networking KiB | GPU count/MiB |
|---|---:|---|---:|---|
| 1 | 0 | 1 / 27193 | 9074 | 1 / 16.0 |
| 2 | 0 | 1 / 27193 | 8850 | 1 / 15.9 |
| 3 | 0 | 1 / 27193 | 8786 | 1 / 16.0 |
| 4 | 0 | 1 / 27193 | 8786 | 1 / 16.0 |
| 5 | 0 | 1 / 27193 | 8594 | 1 / 15.7 |

Во время первого реального YouTube playback WebContent был126.9 MiB; на pause1s он завершился. GPU обслуживается WebKit: может завершиться по idle timeout и затем появиться с другим PID при новом playback, одновременно количество не превышало одного. К final quiet30s GPU завершён, остаётся **один Networking8546KiB (8.35MiB)**. Он не исчезает после каждой паузы; исправлено накопление нового Networking процесса при каждом открытии.

После завершения QA ни главный PID25670, ни один из ранее атрибутированных WebKit PID не остался жив (`post-exit-processes.json`). Disposable servers завершены runner cleanup. Только `.tools/NimboMemorySequence.app` удалена из LaunchServices registration; реальный профиль/приложение не изменялись.

## Воспроизведение

```sh
python3 windows-client/scripts/test-macos-memory.py \
  --binary .tools/NimboMemorySequence.app/Contents/MacOS/Nimbo \
  --phase sequence --cycles 5 --physical-camera --blur --online-youtube \
  --launchservices --offscreen --vmmap --webkit-processes \
  --production-memory-relief --final-quiet-cleanup \
  --output artifacts/mac-memory-final-real-youtube
```

QA executable UUID: `4C93F5AD-3311-3597-9C17-30D9BF72DA3D`. Эта серия не повторяет двусторонний Windows звонок: его ранее подтвердил пользователь. Она проверяет пять join/leave, настоящие local capture/encode callbacks, playback/pause и освобождение на macOS. Визуальная оценка волос/лица не подменяется FPS и memory метриками.
