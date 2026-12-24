# Научные школы — Вычислительный воркер (C++)

Backend для загрузки научных данных и выделения сообществ алгоритмами
GVE-Leiden, SNAP BigCLAM и GraphChi LPA.

## Требования к окружению (WSL: Ubuntu)

Для локальной сборки необходимы компилятор C++26 (в CI используется GCC 15) и OpenMP, CMake, vcpkg, а также инструменты Git, Ninja, zip/unzip, tar, curl и pkg-config.

```bash
sudo apt update
sudo apt install -y build-essential cmake ninja-build git zip unzip tar curl pkg-config libomp-dev
```

## Настройка локального окружения

Скопировать содержание `/.env.example` из корня проекта в `/.env`, заполнить пароли своими значениями.

Для сборки C++ отдельно используется `science-schools/.env` (**из корня репозитория**) с локальным путём к vcpkg:

```env
VCPKG_ROOT=/home/ВАШ_ПОЛЬЗОВАТЕЛЬ_WSL/vcpkg
```


## Использование и запуск (Команды Makefile)

Для локальной сборки укажите `VCPKG_ROOT` в `.env` в корне репозитория. Сборка выполняется из директории `/backend/`.

1. **Первоначальная инициализация сборки (выполняется один раз):**
   ```bash
   make init
   ```
   *Команда автоматически сконфигурирует CMake и скачает необходимые пакеты (например, fmt) через тулчейн vcpkg.*

2. **Запуск вычислительного воркера:**
   ```bash
   make run
   ```
   *Команда выполнит инкрементальную пересборку и запустит backend. При
   `ingestion.source: api` он загрузит данные OpenAlex и запустит выбранные
   алгоритмы. При `database` он рассчитает сообщества по уже сохранённым данным.*

3. **Очистка артефактов сборки:**
   ```bash
   make clean
   ```

## Режимы импорта

Источник задаётся только полем `ingestion.source` в [backend/config.json](./backend/config.json):

- `api` — выборка 10 000 авторов, у которых СПбГУ (Россия) указан среди последних известных организаций в OpenAlex (`last_known_institutions.id:I172901346`). Фильтр учитывает аффилиацию, без проверки гражданства; `ingest_concurrency` также используется в snapshot-режиме;
- `database` — пересчёт сообществ по уже сохранённому графу без обращения к OpenAlex;
- `snapshot` — бесплатный публичный снапшот `works` из S3, без API-ключа.

В snapshot-режиме можно выбрать способ получения `.gz`-файлов:

- `"mode": "download"` — получать manifest и скачивать отсутствующие файлы заново;
- `"mode": "archive"` — не обращаться к сети и читать уже сохранённые файлы.

Для archive-режима поддерживается рекурсивный layout OpenAlex:

```text
archive_dir/
└── updated_date=YYYY-MM-DD/
    └── part_XXXX.gz
```

Если `release_date` не указан, backend читает все каталоги `updated_date=*`
и все partition-файлы внутри них. Файлы сортируются по дате обновления и номеру
partition, поэтому более новая версия работы заменяет более раннюю.

```json
"snapshot": {
  "mode": "archive",
  "archive_dir": "/var/lib/science-schools/snapshot",
  "download_percent": 100
}
```

При Docker Compose локальный каталог задаётся переменной `OPENALEX_SNAPSHOT_DIR`
в корневом `.env`. Он монтируется только для чтения в контейнер backend:

```bash
OPENALEX_SNAPSHOT_DIR=/mnt/openalex/snapshot
```

Запуск Compose использует это значение автоматически:

```bash
docker compose up --build
```

Внутри контейнера этот каталог доступен как
`/var/lib/science-schools/snapshot`, поэтому в `backend/config.json`
укажите `"archive_dir": "/var/lib/science-schools/snapshot"`.

Для первого запуска снапшота с одним GraphChi LPA поставьте в JSON:

```json
"ingestion": { "source": "snapshot" },
"snapshot": { "download_percent": 0.01 },
"pipeline": { "algorithms": ["graphchi"], "parallelism": 2, "graphchi_memory_mb": 256 }
```

`pipeline.algorithms` задаёт список из `leiden`, `bigclam`, `graphchi`. По умолчанию запускаются все три алгоритма. Пустой список `[]` отключает кластеризацию. В режиме `ingestion.source = "database"` backend при таком списке пропускает чтение графа и оставляет сохранённые результаты без изменений. Можно также использовать старое поле `pipeline.algorithm` со значением `all` или `graphchi` вместо списка. Leiden и BigCLAM при совместном запуске делят потоки (минимум 2). GraphChi запускается после них и использует все выделенные потоки. Для одного алгоритма допускается один поток.

`snapshot.download_percent` выбирает `ceil(F*p/100)` файлов из манифеста. При `100` будут выбраны все файлы `works`. Если выбран только GraphChi, до `ingest_concurrency` потоков скачивают и разбирают файлы параллельно. Каждый поток пишет порции записей во временный файл на диске. Backend записывает файлы в PostgreSQL по мере готовности и удаляет их после записи. При дубликатах приоритет сохраняется за первой записью в порядке выбранных файлов. При ошибке чтения неполный файл удаляется до следующей попытки. Больше потоков требует больше места во временном каталоге. Число потоков GraphChi задаётся отдельно через `pipeline.parallelism`. Если выбран Leiden или BigCLAM, backend читает файлы параллельно согласно `ingest_concurrency` и хранит записи в оперативной памяти. Если дата опубликованного снапшота и доля файлов совпадают, backend рассчитывает только недостающие алгоритмы по сохранённому графу. Для принудительного пересчёта используйте `ingestion.source = "database"`.

При потоковом импорте GraphChi каждые 10 секунд появляется событие `snapshot_transfer`. Поля `downloaded_gb`, `total_gb` и `percent` показывают объём сжатых данных, `speed_mb_s` — полезную скорость за последний интервал. При повторной попытке счётчик файла сбрасывается. Оценка `eta_seconds` относится только к скачиванию и равна `null`, если оценить время нельзя. `active_workers` показывает число активных загрузок, `downloaded_files` — число готовых файлов, `staged_files` — сколько уже записано во временную таблицу PostgreSQL.

GraphChi читает связи авторов со статьями из PostgreSQL порциями. Вершины графа — авторы и статьи. В таблице author_communities сохраняются только метки авторов. При включённом GraphChi импорт сохраняет связи авторов со статьями и пропускает запись пар соавторов в PostgreSQL. Если вместе с GraphChi выбраны Leiden или BigCLAM, для них пары строятся в памяти. Для просмотра и поиска соседей API вычисляет нужные пары из связей авторов со статьями. Для снапшота включён принудительный дисковый режим GraphChi. Для API и базы данных GraphChi сам выбирает режим в зависимости от размера графа и доступной памяти. GraphChi строит шард-файлы и пишет бинарную метку сообщества для каждой вершины. Приложение читает метки пакетами и сохраняет сообщества и темы в PostgreSQL. `graphchi_memory_mb` задаёт ориентир для шардирования и обработки окон, поэтому пиковая память процесса может превышать это значение. Для импорта нужно место на диске PostgreSQL, а для списка рёбер и шардов — на диске временного каталога backend (`TMPDIR` на Linux/macOS, по умолчанию `/tmp` в контейнере).

После изменения конфига запустите backend через `make init` (один раз) и `make run` из `backend/`, либо через `docker compose up --build` из корня проекта. Строка подключения к PostgreSQL задаётся в корневом `.env`. В логах смотрите события `snapshot_manifest`, `snapshot_download_started`, `snapshot_download_progress`, `snapshot_download_finished` и итог `snapshot_pipeline` со статусом `success`, `partial` или `failed`. В режиме снапшота HTTP-сервер начинает слушать порт сразу после подключения к БД. Фоновый импорт проверяет манифест при запуске и затем каждые 24 часа. Граф и результаты выбранных алгоритмов публикуются одной транзакцией. Пока идёт импорт или если расчёт завершился ошибкой, API продолжает обслуживать предыдущую версию данных.

## Запуск модулей

PostgreSQL и backend:

    docker compose up --build -d

Только PostreSQL:

    docker compose up postgres --build -d

backend локально (из директории backend):

    make clean && make init
    make run

frontend (из директории frontend):

    npm install
    npm run dev

## Backend tests

Из корня репозитория настройте и соберите тесты:

```bash
cmake -S backend -B backend/build -DBUILD_TESTING=ON
cmake --build backend/build -j4
```

Запустить только unit-тесты (PostgreSQL не нужен):

```bash
ctest --test-dir backend/build -L '^unit$' --output-on-failure
```

Интеграционные тесты репозиториев требуют отдельной тестовой PostgreSQL и
переменной окружения `SCIENCE_TEST_DATABASE`. В ней передаётся строка
подключения SOCI/libpq. Например, если PostgreSQL доступен на локальном порту
5433:

```bash
export SCIENCE_TEST_DATABASE="host=127.0.0.1 port=5433 dbname=science_schools_test user=science_test password=change_me"
ctest --test-dir backend/build -L '^integration$' --output-on-failure
```

Замените адрес, порт, имя базы, пользователя и пароль на параметры вашей
тестовой БД. Пользователь БД должен иметь право создавать схемы. Каждый тест
создаёт отдельную временную схему и удаляет её после завершения. Если
`SCIENCE_TEST_DATABASE` не задана, PostgreSQL-тесты пропускаются. В CI эта
переменная задаётся в workflow автоматически.

## C++ модуль векторизации текста

`backend_embeddings` использует ONNX Runtime и SentencePiece, чтобы получить
вектор через `intfloat/multilingual-e5-small`. `E5Embedder::Embed` принимает
текст запроса или статьи, добавляет нужный префикс `query: ` или `passage: `,
усредняет выход модели и нормализует вектор размерности 384. Сервер загружает
модель один раз при запуске из `semantic_model_dir` в `backend/config.json`;
путь можно переопределить переменной `SEMANTIC_MODEL_DIR`. Если файлы модели
отсутствуют, сервер завершится с ошибкой. Docker-образ включает модель и
необходимые библиотеки.

При включённой модели нужен PostgreSQL с pgvector (входит в Docker Compose).
При первом запуске сервер создаёт расширение `vector` в схеме `public`
и индекс HNSW. Если у пользователя БД нет таких прав, администратор должен
заранее выполнить `CREATE EXTENSION IF NOT EXISTS vector WITH SCHEMA public`.
Фоновый поток индексирует непустые аннотации и продолжает работу после
перезапуска. Пока идёт индексация, поиск видит только обработанные статьи.
Для старых снимков без сохранённых аннотаций потребуется повторный импорт.

`GET /search/semantic?q=...&algorithm=leiden|bigclam|graphchi` возвращает до
100 ближайших статей в `articles` с полями `article_id`, `title`, `abstract`, `authors` и `similarity` (косинусное сходство по убыванию).
Массив `authors` содержит `id` и `name` авторов конкретной статьи из локального графа,
включая авторов без сообщества. Необязательный
параметр `min_similarity` от −1 до 1 отсекает статьи до подсчёта сообществ.
Например, `/search/semantic?q=computer%20vision&algorithm=leiden&min_similarity=0.8`.
По умолчанию порог не применяется.
Для подсветки графа ответ включает до 20 `communities` с `community_id`,
`matched_author_ids` и `matched_article_count` из последнего запуска алгоритма.
Один автор может входить в несколько сообществ. Поле `total_communities`
учитывает все найденные сообщества до ограничения выдачи.

Для теста с реальной моделью нужны два файла, которые не входят в Git:

```bash
mkdir -p backend/models/e5
curl -L --fail https://huggingface.co/intfloat/multilingual-e5-small/resolve/main/onnx/model_O4.onnx -o backend/models/e5/model_O4.onnx
curl -L --fail https://huggingface.co/intfloat/multilingual-e5-small/resolve/main/onnx/sentencepiece.bpe.model -o backend/models/e5/sentencepiece.bpe.model
```

Проверка с реальной моделью:

```bash
SCIENCE_E5_MODEL_DIR="$(pwd)/backend/models/e5" \
  ctest --test-dir backend/build \
  -R '^(embedding:|semantic route:)' --output-on-failure
```

ONNX Runtime C++ SDK скачивается при конфигурации CMake. Если он установлен
локально, можно передать `-DONNXRUNTIME_ROOT=/путь/к/SDK`.

Импорт статей через OpenAlex API или снапшот восстанавливает текст аннотации
из `abstract_inverted_index` и сохраняет его в PostgreSQL. Если OpenAlex не
предоставил аннотацию, поле остаётся пустым. Уже импортированные статьи
получат аннотации после повторного импорта.

## REST API

`GET /graph/options` возвращает выбранные в конфиге алгоритмы и флаг `preview`. Для снапшота интерфейс запрашивает `/graph?preview=1` и показывает подграф первых 1000 авторов по ID. Поиск по имени или ID работает по всей базе. Без параметра `preview` запрос возвращает полный граф и может потребовать много памяти.

`GET /graph?algorithm=leiden|bigclam|graphchi` возвращает граф: авторов, рёбра и
принадлежности авторов к сообществам выбранного алгоритма. По умолчанию
используется `leiden`. В ответе нет внутреннего `run_id`; для узла поле
`communities` содержит все его принадлежности.

`GET /communities/leiden`, `GET /communities/bigclam` и
`GET /communities/graphchi` возвращают сводку по
сообществам выбранного алгоритма (`community_id` и `member_count`), без
повторной выдачи графа.

`GET /communities/{algorithm}/{community_id}/topics` возвращает до пяти тем
указанного сообщества, отсортированных по убыванию агрегированного веса.
`algorithm` принимает `leiden`, `bigclam` или `graphchi`. Вес темы
складывается из OpenAlex score,
умноженного на произведение принадлежностей авторов статьи: `1` для авторов
сообщества и `0.01` для остальных. Поэтому статьи с авторами из нескольких
сообществ дают ненулевой вклад каждому из них. При ingest-е backend запускает
эту агрегацию отдельно для Leiden, BigCLAM и GraphChi; результаты трёх алгоритмов
хранятся отдельно. GraphChi запускает распространение меток (LPA) на
двудольном графе авторов и статей после выбранных Leiden и BigCLAM. Для него рёбра
неориентированные и без весов; метки пересчитываются максимум за 20 итераций.
На время расчёта GraphChi создаёт файлы рёбер, шардов и меток в системном
временном каталоге и удаляет их после получения результата. Нужны свободное
место на диске и право записи во временный каталог. GraphChi запускается
отдельным процессом `graphchi_worker` (C++14). Исходники версии
`6461c89f217f63482e2468d776bb942067f8288c` загружаются CMake при сборке.
Параметры backend и алгоритмов, включая
`bigclam_communities`, `pipeline.parallelism` и `ingestion.source`, задаются в
[backend/config.json](./backend/config.json). При `ingestion.source: database`
backend не обращается к OpenAlex и повторно запускает алгоритмы по графу и
темам, уже сохранённым в PostgreSQL. Путь к файлу можно переопределить через
`CONFIG_PATH`. Параметр `show_timer_logs` включает (`true`) или отключает
(`false`) вывод замеров времени операций во всех режимах. Строка подключения и необязательные
`OPENALEX_MAILTO`/`OPENALEX_API_KEY` остаются переменными окружения.
Для запросов с ключом добавьте `OPENALEX_API_KEY=ваш_ключ` в корневой `.env`:
локальный запуск Makefile передаёт переменные из него, а Docker Compose —
backend-контейнеру. Без ключа OpenAlex используется в бесплатном режиме.
`BACKEND_HOST`, `BACKEND_PORT`, `FRONTEND_PORT`, `DB_POOL_SIZE` и `LOG_LEVEL`
также могут переопределять соответствующие значения из JSON. `run_id`
используется только внутри backend и не является частью HTTP API.
