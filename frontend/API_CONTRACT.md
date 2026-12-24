// ============================================================================
// API Contract — Science Schools Graph
// ============================================================================
//
// ОБЩИЕ ПРИНЦИПЫ
// - Для отображения GraphChi используется GET /graph?algorithm=graphchi.
// - Все графовые ответы — единый ApiGraphResponse.
// - v_cap — лимит на отображение, не на скачивание. Лимит на скачивание сделаете на бэкенде есои чо, для ai сводки в том числе
// - В ответах НЕТ локальных id (id, community_id). Только gid (глобальные стабильные id).
// - Локальные id (для нумерации в UI) фронт присваивает сам.
// - type узла: 'person' | 'community'. В Leiden — только 'person'.
// - Поиск по имени автора — только Leiden, переключает режим на Leiden.
// - Поиск только по фильтрам (без имени) — в текущем режиме, режим не меняет.
// - GraphChi возвращает авторские узлы и рёбра с метками сообществ.

// ============================================================================
// МОДЕЛИ
// ============================================================================

// Автор (type: 'person'). Используется в режимах Leiden и GraphChi.
{
  "author_gid": 42,                  // number, стабильный id автора
  "name": "Кузнецова 3",             // string, отображаемое имя
  "type": "person",                  // 'person'
  "cluster_id": 3,                   // number | null, id кластера Leiden (только Leiden; для будущей подсветки)
  "institution_name": "СПбГУ",       // string | null, организация
  "community_gids": [1027, 2041]     // number[], принадлежность к сообществам
}

// Сообщество (type: 'community'). Встречается только в BigCLAM.
{
  "community_gid": 1027,             // number, стабильный gid сообщества
  "type": "community",               // 'community'
  "member_count": 12                 // number, число участников
  // name не передаётся — фронт строит "Сообщество <gid>"
}

// Связь. source/target — числа gid (author_gid или community_gid).
{
  "source": 42,                      // number, gid узла-источника
  "target": 7,                       // number, gid узла-цели
  "weight": 3                        // number | undefined, вес связи
}

// ApiGraphResponse — единый ответ всех графовых эндпоинтов.
{
  "algorithm": "leiden",             // 'leiden' | 'bigclam' | 'graphchi'
  "nodes": [ /* person[] и/или community[] */ ],
  "links": [ /* связи */ ],
  "main_node_id": 42                 // number | null, gid главной найденной вершины (для подсветки)
}

// GraphFilters — фильтры, передаваемые в /graph/leiden и /graph/bigclam.
{
  "query": "Кузнецова",              // string | null, поиск по имени/ID автора
  "community_gids": [1027, 2041],    // number[] | null, глобальные id сообществ (дриллдаун)
  "depth": 1,                        // number, глубина окрестности при query
  "extra": {}                        // object, задел под будущие фильтры
}

// ============================================================================
// ЭНДПОИНТЫ
// ============================================================================

// ----------------------------------------------------------------------------
// POST /graph/leiden
// Назначение: Leiden-граф авторов по фильтрам; поиск по имени; дриллдаун по сообществам.
// Узлы ответа: только type === 'person'. Сообществ и community_gids нет.
// ----------------------------------------------------------------------------

// Тело запроса:
{
  "filters": {
    "query": "Кузнецова",            // string | null
    "community_gids": [1027, 2041],  // number[] | null
    "depth": 1,                      // number
    "extra": {}
  },
  "v_cap": 128                       // number, лимит на nodes
}

// Ответ:
{
  "algorithm": "leiden",
  "nodes": [
    {
      "author_gid": 42,
      "name": "Кузнецова 3",
      "type": "person",
      "cluster_id": 3,
      "institution_name": "СПбГУ"
    }
  ],
  "links": [
    { "source": 42, "target": 7, "weight": 3 }
  ],
  "main_node_id": 42
}

// Поведение:
// - query задан → поиск автора (по name и по author_gid), окрестность до depth,
//   main_node_id = author_gid найденного.
// - community_gids задан → авторы, принадлежащие хотя бы одному из этих сообществ
//   (фильтрация на бэкенде; фронт memberships не использует).
// - Оба заданы → сначала фильтр по сообществам, потом поиск внутри.
// - Ничего не задано → весь граф (до v_cap).
// - v_cap — жёсткий лимит на nodes; links фильтруются по оставшимся gid.
//
// Используется фронтом:
// - режим «Авторы» (Leiden);
// - поиск по имени (из любого режима, переключает на Leiden);
// - дриллдаун «сообщество → авторы» (из BigCLAM);
// - TopicExplorer → «В графе» (filters.query = String(author_gid)).

// ----------------------------------------------------------------------------
// POST /graph/bigclam
// Назначение: BigCLAM-граф: сообщества + авторы.
// Узлы ответа: type === 'community' и type === 'person'.
// ----------------------------------------------------------------------------

// Тело запроса:
{
  "filters": {
    "community_gids": null,          // number[] | null, задел
    "extra": {}
  },
  "v_cap": 128                       // number, лимит на число СООБЩЕСТВ в nodes
}

// Ответ:
{
  "algorithm": "bigclam",
  "nodes": [
    {
      "community_gid": 1027,
      "type": "community",
      "member_count": 12
    },
    {
      "author_gid": 42,
      "name": "Кузнецова 3",
      "type": "person",
      "community_gids": [1027],
      "institution_name": "СПбГУ"
    }
  ],
  "links": [
    { "source": 1027, "target": 2041, "weight": 5 }
  ],
  "main_node_id": null
}

// Поведение:
// - v_cap ограничивает число сообществ в nodes.
// - Авторы (type: 'person') отдаются все, кто принадлежит этим сообществам.
// - links — только community_gid ↔ community_gid. Связей авторов нет.
// - main_node_id — всегда null (поиск по имени уходит в Leiden).
//
// Используется фронтом:
// - режим «Сообщества» (BigCLAM); отображаются только type === 'community';
// - скачивание JSON (только type === 'person').

// ----------------------------------------------------------------------------
// GET /graph?algorithm=leiden|bigclam|graphchi
// max_authors — необязательный query-параметр, по умолчанию 20000;
// backend ограничивает его значением 100000. Ограничивает число авторов,
// topics и communities не ограничиваются этим параметром.
// Ответ содержит авторские узлы и связи; метки передаются в communities.
// ----------------------------------------------------------------------------

// GET /graph/cluster-neighborhood
// Обязательные параметры: algorithm — leiden | bigclam | graphchi;
// community_id — целочисленный ID сообщества.
// Необязательные: depth — глубина обхода (по умолчанию 1),
// v_cap — максимум авторов (по умолчанию 500, максимум 3000).
// Ответ совпадает по форме с /graph: algorithm, nodes, links.
// ----------------------------------------------------------------------------

// GET /communities/{algorithm}/{communityId}/topics
// Назначение: темы сообщества для правой шторки.
// Параметры: algorithm — 'leiden' | 'bigclam' | 'graphchi'; communityId — ID сообщества.
// Имя параметра communityId не меняем, но передаётся gid.
// ----------------------------------------------------------------------------

// Ответ:
[
  {
    "topic_id": "t1",                // string, id темы
    "name": "Машинное обучение",     // string, название темы
    "weight": 0.912,                 // number, вес темы в сообществе
    "article_count": 42              // number, число статей
  }
]

// Используется фронтом: правая шторка, «Популярные темы научной школы».
// Вызывается только когда у выбранного узла есть community_gid (BigCLAM).

// ----------------------------------------------------------------------------
// POST /ai/summary
// Назначение: генерация сводки ИИ по полному графу.
// ----------------------------------------------------------------------------

// Тело: SerializableGraph — полный граф (не обрезанный v_cap).
// Структура nodes/links — как в ApiGraphResponse; memberships — объект author_gid → number[] (community_gids).
{
  "algorithm": "leiden",
  "nodes": [ /* person[] (Leiden) или community[]+person[] (BigCLAM) */ ],
  "links": [ /* связи */ ],
  "memberships": { "42": [1027, 2041] }
}

// Ответ:
{
  "summary": "Текст сводки…"         // string, сгенерированная сводка
}

// Используется фронтом: левая шторка, вкладка «Сводка ИИ».
// Отправляется полный граф (lastFullJsonRef), бэкенд обрезает при необходимости.

// ----------------------------------------------------------------------------
// GET /topics
// Назначение: список доступных тем для TopicExplorer.
// ----------------------------------------------------------------------------

// Ответ:
[
  {
    "topic_id": "t1",                // string, id темы
    "topic_name": "Машинное обучение", // string, название
    "article_count": 42              // number, число статей
  }
]

// ----------------------------------------------------------------------------
// GET /clusters/{algorithm}/topics?topic_id=...
// Назначение: кластеры по выбранной теме.
// Query: topic_id — string.
// min_members >= 1 (целое, по умолчанию 1), min_topic_weight >= 0 (по умолчанию 0).
// sort=id (по умолчанию), size или weight. Размер и вес по убыванию,
// при равенстве — по возрастанию community_id. Неверные фильтры дают HTTP 400.
// ----------------------------------------------------------------------------

// Ответ:
[
  {
    "community_id": 3,               // number, id кластера/сообщества (в этом эндпоинте — локальный id кластера)
    "member_count": 12,              // number, число участников
    "topic_weight": 1.84,            // number, суммарный вес темы
    "topic_article_count": 7,        // number, число статей по теме
    "authors": [
      {
        "author_id": 42,             // number, author_gid
        "openalex_id": "A123",       // string, OpenAlex ID
        "name": "Кузнецова"          // string, имя
      }
    ]
  }
]

// ----------------------------------------------------------------------------
// GET /authors/by-topic?topic_id=...&...filters
// Назначение: авторы по выбранной теме с фильтрами.
// Query: topic_id, organization, name, min_articles, year_from, year_to,
//        min_score, min_collaborators, sort, limit, offset.
// ----------------------------------------------------------------------------

// Ответ:
{
  "items": [
    {
      "author_id": 42,               // number, author_gid
      "openalex_id": "A123",         // string, OpenAlex ID
      "name": "Кузнецова",           // string, имя
      "institution_name": "СПбГУ",   // string | null, организация
      "article_count": 7,            // number, публикаций по фильтрам
      "last_year": 2024              // number | null, последний год в выборке
    }
  ],
  "has_more": false,                 // boolean, есть ли следующая страница
  "limit": 50,                       // number, размер страницы
  "offset": 0                        // number, смещение
}

// ============================================================================
// УДАЛЯЕМЫЕ ЭНДПОИНТЫ
// ============================================================================
//
// GET  /graph?algorithm=...           → текущий endpoint чтения графа;
//                                        max_authors ограничивает авторские узлы.
// GET  /graph/neighborhood           → POST /graph/leiden (filters.query = String(author_gid))
// POST /graph/by-communities         → POST /graph/leiden (filters.community_gids)
// POST /graph/export                 → не нужен (фронт хранит полный ответ)

// ============================================================================
// ФОРМАТ СКАЧИВАЕМОГО JSON
// ============================================================================

// Leiden-режим — весь ответ /graph/leiden (без обрезки v_cap):
{
  "algorithm": "leiden",
  "nodes": [ /* все person (author_gid, name, type, cluster_id, institution_name) */ ],
  "links": [ /* все связи */ ]
}

// BigCLAM-режим — только type === 'person' из ответа /graph/bigclam:
{
  "algorithm": "bigclam",
  "nodes": [ /* только person (author_gid, name, type, community_gids, institution_name) */ ]
}

// ============================================================================
// ПОВЕДЕНИЕ ФРОНТА
// ============================================================================
//
// Режим «Авторы» (Leiden):
//   POST /graph/leiden с текущими фильтрами.
//   Узлы: только person. Отображаются все.
//
// Режим «Сообщества» (BigCLAM):
//   POST /graph/bigclam.
//   Отображаются только type === 'community' (id = "community-<community_gid>",
//   name = "Сообщество <community_gid>"). Авторы держатся для скачивания.
//
// Режим GraphChi:
//   GET /graph?algorithm=graphchi.
//   Авторские узлы и связи показываются напрямую; цвет узла соответствует метке.
//
// Поиск по имени:
//   Leiden:  POST /graph/leiden с filters.query. Подсветка main_node_id.
//   BigCLAM: подсказка «режим будет переключён в Leiden»,
//            POST /graph/leiden с filters.query, переключение режима,
//            подсветка main_node_id.
//
// Поиск только по фильтрам (без имени):
//   Остаётся в текущем режиме. Leiden → /graph/leiden; BigCLAM → /graph/bigclam.
//
// Дриллдаун «сообщества → авторы»:
//   Из BigCLAM берём community_gids выделенных сообществ,
//   POST /graph/leiden с filters.community_gids, переключение в Leiden.
//   drilldownCommunityGids — состояние на фронте.
//
// TopicExplorer → «В графе»:
//   POST /graph/leiden с filters.query = String(author_gid).
//   Имя хука fetchNeighborhood сохраняется, но запрос — новый.
//
// Скачивание:
//   lastFullJsonRef.
//   Leiden:  весь ответ.
//   BigCLAM: только nodes с type === 'person'.
//
// Сводка ИИ:
//   POST /ai/summary с полным графом (lastFullJsonRef).
//   Для GraphChi пока не поддерживается.
//
// Темы сообщества:
//   GET /communities/{algorithm}/{communityId}/topics, communityId = community_gid.
//
// Правая шторка:
//   community → показывает community_gid и member_count.
//   person    → показывает author_gid, institution_name; в BigCLAM — список community_gids.
//   В Leiden community_gid нет — секция скрыта.

// ============================================================================
// ПОДТВЕРЖДЕНО
// ============================================================================
//
// - В ответах нет id, community_id, weighted_degree, координат.
// - id узла для force-graph фронт строит сам: "author-<author_gid>" / "community-<community_gid>".
// - Локальный номер сообщества фронт присваивает сам (для нумерации в UI).
// - id узла-сообщества = "community-<community_gid>"; name = "Сообщество <community_gid>".
// - community_gid стабилен между /graph/bigclam, /graph/leiden, /communities/.../topics.
// - В /graph/leiden узлов-сообществ нет; community_gids у авторов нет.
// - В /graph/bigclam links — только community ↔ community; связей авторов нет.
// - main_node_id в /graph/bigclam — всегда null.
// - Скачивание BigCLAM — только nodes (person), без links.
// - Сводка ИИ — полный граф (lastFullJsonRef), бэкенд обрезает.
// - GET /graph/neighborhood удаляется, заменяется на POST /graph/leiden;
//   имя хука fetchNeighborhood сохраняется.
// - GET /graph (старый) удаляется.
