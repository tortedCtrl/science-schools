# Выгрузка российских работ OpenAlex через BigQuery Sandbox

Утилита выполняет read-only запрос к таблице OpenAlex Works в BigQuery и
сохраняет работы с аффилиациями российских учреждений в локальные gzip JSONL
файлы. Постоянная таблица BigQuery не создаётся.

## Ограничения Sandbox

BigQuery Sandbox предоставляет до 1 TiB обработанных запросами данных в месяц
и пожизненный лимит хранения 10 GiB. Sandbox не поддерживает DML. Утилита
использует только `SELECT`, скачивает временный результат запроса на диск и
ограничивает сканирование одного запроса значением 1 TiB. Месячная квота
общая для проекта, поэтому запросы, выполненные ранее в этом проекте, уже
могли её израсходовать.

Временные результаты BigQuery хранятся до 24 часов. Локальная контрольная
точка позволяет продолжить скачивание результата того же запроса, не запуская
повторное полное сканирование. Если временный результат истечёт, утилита
остановится и не запустит новый запрос автоматически.

Запрос выбирает только поля, нужные приложению, и только авторства с
аффилиациями, где `country_code = "RU"`. Это уменьшает объём считываемых и
выгружаемых данных. Оценка dry run показывает объём чтения BigQuery, но не
предсказывает размер сжатых файлов на локальном диске.

## Что требуется для запуска

1. Создать или выбрать Google Cloud проект и включить для него BigQuery
   Sandbox. Для Sandbox не требуется добавлять платёжную карту или связывать
   проект с billing account.
2. Установить [Google Cloud CLI](https://cloud.google.com/sdk/docs/install).
   Он нужен для Application Default Credentials.
3. Установить зависимости утилиты и пройти аутентификацию:

   ```sh
   python3 -m venv .venv-bigquery
   source .venv-bigquery/bin/activate
   python -m pip install -r tools/openalex_bigquery/requirements.txt
   gcloud auth application-default login
   ```

4. Подготовить локальную директорию с достаточным свободным местом для
   выгрузки. Утилита не может заранее точно оценить итоговый размер этих файлов.

## Проверить объём сканирования

Укажите ID своего Sandbox проекта. Команда делает только dry run: не запускает
полное чтение таблицы и не создаёт постоянную таблицу:

```sh
python tools/openalex_bigquery/export_openalex_russian.py estimate \
  --project YOUR_SANDBOX_PROJECT
```

Перед запуском проверьте, что показанная оценка не превышает оставшуюся
месячную квоту проекта. Скрипт проверяет, что запрос укладывается в 1 TiB, но
не может узнать, сколько квоты уже использовано другими запросами проекта.
Dry run также проверит, что заданная ниже исходная таблица доступна и SQL
соответствует её схеме.

## Выполнить и продолжить выгрузку

Используйте один и тот же `--release-id` при первом запуске и при
возобновлении. Замените ID проекта и путь на свои:

```sh
python tools/openalex_bigquery/export_openalex_russian.py export \
  --project YOUR_SANDBOX_PROJECT \
  --output-dir /run/media/ctrl/Elements/openalex-export \
  --release-id russian-bigquery-2026-12-22
```

По умолчанию источник — `bigquery-public-data.openalex.works`. Если dry run
сообщит, что таблица или её поля не найдены, задайте верный источник через
`--source-table`.

Файлы будут записаны в:

```text
/run/media/ctrl/Elements/openalex-export/russian-bigquery-2026-12-22/
  part_00000.gz
  part_00001.gz
  ...
```

Каждый gzip-файл содержит JSON Lines и не более 100 000 работ. Рядом будет
файл `.export-state.json` с ID запроса и прогрессом. Если процесс остановится,
повторите ту же команду с теми же `--output-dir` и `--release-id` в течение
24 часов. Не удаляйте контрольную точку, если нужно продолжить существующую
выгрузку.

Если результат BigQuery истёк, для нового полного сканирования укажите новый
`--release-id`. Оно снова использует месячную квоту Sandbox.

## Передать выгрузку приложению

В корневом `.env` задайте путь к каталогу, внутри которого находится
директория с `part_*.gz`:

```dotenv
OPENALEX_SNAPSHOT_DIR=/run/media/ctrl/Elements/openalex-export
```

`docker-compose.yml` монтирует этот путь в backend-контейнер как
`/var/lib/science-schools/snapshot` только для чтения. В `backend/config.json`
укажите корректный ключ `snapshot` и ID каталога выгрузки:

```json
{
  "ingestion": { "source": "snapshot" },
  "snapshot": {
    "mode": "archive",
    "archive_dir": "/var/lib/science-schools/snapshot",
    "release_date": "russian-bigquery-2026-12-22",
    "download_percent": 100,
    "filter_russian_authors": false
  },
  "pipeline": {
    "algorithms": ["graphchi"],
    "parallelism": 4,
    "graphchi_memory_mb": 256
  }
}
```

При `filter_russian_authors: false` backend пропускает сбор российских
авторских ID и повторную фильтрацию работ, затем запускает алгоритмы,
заданные в `pipeline.algorithms`. В примере выбран только GraphChi; для Leiden
и/или BigClam измените этот массив.

Ветка `community` уже содержит флаг `filter_russian_authors`. После ребейза
для использования изменений нужно пересобрать backend Docker-образ и
перезапустить контейнер:

```sh
docker compose build backend
docker compose up -d backend
```

## Что сейчас не настроено в проверенной среде

- Не найдена команда `gcloud`; Google Cloud CLI нужно установить.
- Файл Application Default Credentials отсутствует; нужно войти командой
  `gcloud auth application-default login`.
- В текущем Python-окружении не установлен пакет `google-cloud-bigquery`;
  установите зависимости из `requirements.txt`.
- BigQuery dry run не запускался, поэтому доступность таблицы
  `bigquery-public-data.openalex.works`, соответствие SQL её реальной схеме и
  оценка объёма чтения пока не подтверждены.
- В `backend/config.json` для BigQuery-выгрузки нужно указать каталог экспорта
  в `snapshot.release_date` и установить `filter_russian_authors` в `false`.
- Контейнер backend сейчас остановлен (код завершения 137). Docker-образ нужно
  пересобрать с актуальным исходным кодом, затем запустить backend.
- На диске `/run/media/ctrl/Elements` при последней проверке свободно около
  165 GiB. Размер выгрузки заранее неизвестен, поэтому перед экспортом
  убедитесь, что выбранная директория находится на диске с достаточным местом.

## Проверки утилиты

```sh
python -m unittest discover -s tools/openalex_bigquery
```
