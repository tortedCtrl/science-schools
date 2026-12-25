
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
[backend/config.json](../backend/config.json). При `ingestion.source: database`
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

## Frontend

`frontend` — React + TypeScript + Vite. Визуализация графа на canvas. Сборка:

    npm run build

Результат — `frontend/dist`; в Docker-образе раздаётся через `nginx:alpine`.
Адрес API задаётся на этапе сборки переменной `VITE_API_URL`. Порт фронта —
`FRONTEND_PORT` (по умолчанию `5173`); в локальном режиме Vite проксирует
API-запросы к backend. Фронт ходит только через backend API (см. «REST API»),
прямого доступа к БД нет.

Основные модули:

- `GraphView` + `useNodeCanvasObject` — отрисовка узлов-авторов и узлов-сообществ
  (`community-*`), рёбер, зум/пан, d3-force (charge, link, collide, center;
  параметры зависят от алгоритма и числа узлов). Для авторов, входящих в
  несколько сообществ, — секторная раскраска.
- `useBigClamCommunities` — строит узлы-сообщества BigCLAM из `memberships`
  на фронте.
- `useDrilldownColors` — палитра выбранных сообществ; drilldown по `community-*`
  в BigCLAM строится локально из `rawGraph` + `memberships`, без запроса к API.
- `SummaryPanel` + `TopicExplorer` — поиск по темам (кластеры и авторы по теме),
  фильтры авторов, кнопки «Найти» у автора и у кластера.
- `useHotkeys` — горячие клавиши (режимы, зум, drilldown, Escape, экспорт JSON).
- `useGenerateSummary` — сводка ИИ.
- `InfoPanel` — карточка узла, темы сообщества, кнопка скачивания JSON.

### Реализовано во фронтенде

- **Визуализация графа на canvas**: узлы-авторы и узлы-сообщества (`community-*`),
  рёбра, зум/пан, d3-force; секторная раскраска авторов, входящих в несколько
  сообществ.
- **Три режима алгоритмов** — Leiden, BigCLAM, GraphChi (переключатель в шапке
  графа). Под каждый режим — своя загрузка данных и свои параметры раскладки.
- **Drilldown по сообществам в BigCLAM**: двойной клик по `community-*` — подграф
  сообщества строится локально из `rawGraph` + `memberships`, без запроса к API;
  раскраска по выбранным сообществам, Shift+клик/ПКМ — выделение, Escape — назад
  к сообществам.
- **Поиск и фильтры** (`SummaryPanel` + `TopicExplorer`): поиск по научным темам
  (кластеры и авторы по теме), подробные фильтры авторов (имя, организация, годы,
  минимум публикаций, релевантность темы, минимум соавторов, сортировка,
  пагинация). Тема необязательна — при пустой теме `topic_id=''` означает
  «все темы».
- **Кнопка «Найти» у автора** — окрестность автора (`/graph/neighborhood`)
  с учётом ползунков «Глубина поиска» и «Макс. вершин».
- **Кнопка «Найти» у кластера** — подграф кластера/сообщества
  (`/graph/cluster-neighborhood`); в Leiden пунктиром выделяются авторы
  выбранного кластера, в BigCLAM/GraphChi — узел сообщества.
- **Сводка ИИ** (`/ai/summary`) по текущему графу.
- **Экспорт графа в JSON** (`serializeGraphData`), с memberships.
- **Горячие клавиши** (`useHotkeys`): переключение режимов, зум, drilldown,
  Escape, скачивание JSON.
- **Адаптивные шторки-сайдбары**: слева — поиск/фильтры и сводка, справа — инфо
  об узле и темы сообщества; сворачиваются, на узких экранах — сверху/снизу.
