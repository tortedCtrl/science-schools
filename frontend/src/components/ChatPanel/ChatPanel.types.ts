// src/components/ChatPanel/ChatPanel.types.ts
export type ChatMessage = {
    id: string;
    author: 'me' | 'bot';
    text: string;
    ts: number;
};

export interface ChatPanelProps {
    open: boolean;
    onToggle: () => void;
}
