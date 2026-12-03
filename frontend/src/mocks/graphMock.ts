// src/mocks/graphMock.ts
import type { GraphData, GraphNode, GraphLink } from '../types';
import type { CommunityTopic } from '../hooks/backend';

export const USE_MOCK_GRAPH = true; // ← переключатель

// ===================== Leiden (авторы) =====================

const RU_NAMES = [
    'Кузнецова', 'Иванов', 'Петров', 'Смирнова', 'Соколов',
'Попова', 'Лебедев', 'Козлов', 'Новикова', 'Морозов',
];
const INT_NAMES = [
    'Smith', 'Johnson', 'Williams', 'Brown', 'Jones',
'Garcia', 'Miller', 'Davis', 'Rodriguez', 'Martinez',
];

const LEIDEN_AUTHOR_COUNT = 128;

function makeLeidenMock(count = LEIDEN_AUTHOR_COUNT): GraphData {
    const nodes: GraphNode[] = [];
    const links: GraphLink[] = [];

    for (let i = 0; i < count; i++) {
        const isRu = i % 2 === 0;
        const pool = isRu ? RU_NAMES : INT_NAMES;
        const name = `${pool[i % pool.length]} ${Math.floor(i / pool.length) + 1}`;
        nodes.push({
            id: `author-${i}`,
            name,
            community_id: i % 7,
            location: isRu ? 'RU' : 'INT',
            type: i % 11 === 0 ? 'project' : 'person',
            info: `Мок-профиль автора #${i}. Публикации, аффилиации, скрытые связи.`,
        });
    }

    // Детерминированные связи между авторами.
    for (let i = 0; i < count; i++) {
        const deg = 2 + (i % 4);
        for (let k = 0; k < deg; k++) {
            const j = (i * 7 + k * 13 + 3) % count;
            if (j === i) continue;
            const source = `author-${i}`;
            const target = `author-${j}`;
            if (
                links.some(
                    (l) =>
                    (l.source === source && l.target === target) ||
                    (l.source === target && l.target === source)
                )
            ) {
                continue;
            }
            links.push({
                source,
                target,
                isHidden: (i + k) % 9 === 0,
            });
        }
    }

    return { nodes, links };
}

// ===================== BigCLAM (сообщества) =====================

export type BigClamMockResult = {
    nodes: GraphNode[]; // только сообщества
    links: GraphLink[]; // только между сообществами
    memberships: Map<string, number[]>; // authorId → [communityId]
};

function makeBigClamMock(communityCount = 12): BigClamMockResult {
    // Авторы — те же 128, что в leiden-моке, чтобы drill-down показывал
    // реально существующих авторов.
    const leiden = makeLeidenMock(LEIDEN_AUTHOR_COUNT);
    const authorIds = leiden.nodes.map((n) => String(n.id));

    const memberships = new Map<string, number[]>();
    authorIds.forEach((id, i) => {
        memberships.set(id, [i % communityCount]);
    });

    // Только сообщества.
    const nodes: GraphNode[] = [];
    for (let c = 0; c < communityCount; c++) {
        const memberCount = authorIds.filter(
            (_, i) => i % communityCount === c
        ).length;
        nodes.push({
            id: `community-${c}`,
            name: `Сообщество ${c}`,
            community_id: c,
            type: 'community',
            memberCount,
            info: `Мок-описание сообщества #${c}. Научная школа, тематика, участники.`,
        });
    }

    // Плотная сеть связей между сообществами:
    //  - кольцо c → c+1
    //  - хаб community-0 ↔ все остальные
    //  - дальние c → c+5
    const links: GraphLink[] = [];
    const seen = new Set<string>();
    const addLink = (a: number, b: number) => {
        if (a === b) return;
        const lo = Math.min(a, b);
        const hi = Math.max(a, b);
        const key = `${lo}-${hi}`;
        if (seen.has(key)) return;
        seen.add(key);
        links.push({
            source: `community-${a}`,
            target: `community-${b}`,
        });
    };

    for (let c = 0; c < communityCount; c++) {
        addLink(c, (c + 1) % communityCount); // кольцо
        if (c !== 0) addLink(0, c); // хаб
        addLink(c, (c + 5) % communityCount); // дальние
    }

    return { nodes, links, memberships };
}

// ===================== Публичные геттеры =====================

export async function fetchMockLeiden(): Promise<GraphData> {
    await new Promise((r) => setTimeout(r, 200));
    return makeLeidenMock(LEIDEN_AUTHOR_COUNT);
}

export async function fetchMockBigClam(): Promise<BigClamMockResult> {
    await new Promise((r) => setTimeout(r, 200));
    return makeBigClamMock(12);
}

// ===================== Мок тем сообщества =====================

export async function fetchMockCommunityTopics(
    _algorithm: string,
    communityId: number | null
): Promise<CommunityTopic[]> {
    await new Promise((r) => setTimeout(r, 150));
    if (communityId == null) return [];
    return [
        { topic_id: `t-${communityId}-1`, name: 'Машинное обучение', weight: 0.912, article_count: 42 },
        { topic_id: `t-${communityId}-2`, name: 'Квантовые вычисления', weight: 0.734, article_count: 31 },
        { topic_id: `t-${communityId}-3`, name: 'Биоинформатика', weight: 0.521, article_count: 18 },
    ];
}
