# Научные школы — Вычислительный воркер (C++)

Backend для загрузки научных данных и выделения сообществ алгоритмами
GVE-Leiden и SNAP BigCLAM.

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
   `ingestion.source: api` он загрузит данные OpenAlex и запустит Leiden и
   BigCLAM; при `database` повторно рассчитает сообщества по уже сохранённым данным.*

3. **Очистка артефактов сборки:**
   ```bash
   make clean
   ```

## Режимы импорта

Источник задаётся только полем `ingestion.source` в [backend/config.json](./backend/config.json):

- `api` — загрузка российских авторов через OpenAlex API с фильтром `last_known_institutions.country_code:RU` и существующими `ingest_*` параметрами (`ingest_max_authors` — до 2 000 000). Если задан `OPENALEX_API_KEY`, список авторов, выходящий за offset-лимит в 10 000 записей, читается курсором; без ключа действует offset-лимит и превышающий его запрос завершается понятной ошибкой. `ingest_concurrency` также используется в snapshot-режиме;
- `database` — пересчёт сообществ по уже сохранённому графу без обращения к OpenAlex;
- `snapshot` — бесплатный публичный снапшот `works` из S3, без API-ключа.

Для первого запуска снапшота поставьте в JSON:

```json
"ingestion": { "source": "snapshot" },
"snapshot": { "download_percent": 0.01 },
"pipeline": { "parallelism": 2 }
```

Остальные обязательные поля конфига оставьте. `download_percent` выбирает `ceil(F*p/100)` файлов из manifest, а не процент записей или байтов; при `100` будут выбраны все файлы `works`. `ingest_concurrency` задаёт число одновременных загрузок файлов, а `pipeline.parallelism` — общий бюджет потоков алгоритмов (минимум 2), разделяемый между Leiden и BigCLAM. Каждый `.gz` скачивается и распаковывается целиком в RAM, поэтому даже один файл может потребовать несколько гигабайт; большой процент и высокая параллельность могут завершиться по OOM (код 137). Процесс не возобновляет прерванный импорт и при следующем запуске скачивает выбранные файлы заново.

После изменения конфига соберите и запустите backend через `make init` (один раз) и `make run` из `backend/`, либо из корня проекта через `docker compose up --build`. Строка подключения к PostgreSQL должна быть задана в корневом `.env`. HTTP-сервер начинает принимать запросы сразу после подключения к БД. В snapshot-режиме фоновый поток проверяет manifest при запуске и затем каждые 24 часа. Если дата выпуска или `download_percent` отличаются от опубликованных, он скачивает выбранные файлы, строит граф и вычисляет Leiden и BigCLAM. Только после успешного завершения всех этапов граф, темы и результаты обоих алгоритмов заменяются одной транзакцией. При ошибке прежние данные остаются доступными; следующая проверка повторит попытку. На пустой базе до первой успешной загрузки запросы возвращают пустые результаты. Публичный снимок OpenAlex обычно обновляется раз в квартал; проверка раз в день позволяет заметить выпуск после его публикации. В логах смотрите события `snapshot_download_started`, `snapshot_download_progress`, `snapshot_download_finished` и `snapshot_pipeline`.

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

## REST API

`GET /graph?algorithm=leiden|bigclam` возвращает граф: авторов, рёбра и
принадлежности авторов к сообществам выбранного алгоритма. По умолчанию
используется `leiden`. В ответе нет внутреннего `run_id`; для узла поле
`communities` содержит все его принадлежности.

`GET /communities/leiden` и `GET /communities/bigclam` возвращают сводку по
сообществам выбранного алгоритма (`community_id` и `member_count`), без
повторной выдачи графа.

`GET /communities/{algorithm}/{community_id}/topics` возвращает до пяти тем
указанного сообщества, отсортированных по убыванию агрегированного веса.
`algorithm` принимает `leiden` или `bigclam`. Вес темы
складывается из OpenAlex score,
умноженного на произведение принадлежностей авторов статьи: `1` для авторов
сообщества и `0.01` для остальных. Поэтому статьи с авторами из нескольких
сообществ дают ненулевой вклад каждому из них. При ingest-е backend запускает
эту агрегацию отдельно для Leiden и BigCLAM; результаты обоих алгоритмов
хранятся отдельно. Параметры backend и алгоритмов, включая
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
