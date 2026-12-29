import type { Language } from "@/lib/i18n";
import type { LandingContent, PlanWords } from "@/lib/landing";
import { freePlan, perksOf, type Plan } from "@/lib/plans";

// The cards of the landing: name and price always come from the plan, the admin can write the note, the button and the perks in other words

export type PlanCard = Pick<Plan, "id" | "name" | "cents" | "featured"> & { note: string; action: string; perks: string[] };

// Older versions kept a whole card once one word of it changed, so words of ours can stand there as if the admin wrote them.
// They would hold a card on old numbers, so these are known and count as empty
const oldNotes = ["For your first game", "per month", "İlk oyunun için", "aylık"];
const oldPerks: string[][] = [
  ["1 game", "1,000 monthly players", "1 region", "Matchmaking", "100 MB cloud saves", "Community support"],
  ["5 games", "50,000 monthly players", "3 regions", "Matchmaking", "1 GB cloud saves", "Live ops calendar", "Team roles", "Email support"],
  ["Unlimited games", "500,000 monthly players", "All regions", "Matchmaking", "10 GB cloud saves", "Live ops calendar", "Team roles", "Audit log", "Priority support"],
  ["1 oyun", "Ayda 1.000 oyuncu", "1 bölge", "Eşleştirme", "100 MB bulut kaydı", "Topluluk desteği"],
  ["5 oyun", "Ayda 50.000 oyuncu", "3 bölge", "Eşleştirme", "1 GB bulut kaydı", "Canlı etkinlik takvimi", "Ekip rolleri", "E-posta desteği"],
  ["Sınırsız oyun", "Ayda 500.000 oyuncu", "Tüm bölgeler", "Eşleştirme", "10 GB bulut kaydı", "Canlı etkinlik takvimi", "Ekip rolleri", "Denetim kaydı", "Öncelikli destek"],
];

function isOldAction(action: string, name: string) {
  return ["Start for free", "Ücretsiz başla", `Choose ${name}`, `Go ${name}`, `${name}'yu seç`, `${name}'a geç`].includes(action);
}

// The list of today, and the same as older versions had it: without the mails, then without the use, then without the rooms
function areOldPerks(perks: string[], plan: Plan, language: Language) {
  const now = perksOf(plan, language);
  const without = (...lines: number[]) => now.filter((_, index) => !lines.includes(index));
  const known = [now, without(9), without(7, 9), [...without(4, 5, 7, 9, 10), language === "tr" ? "Tüm modüller, her bölge" : "Every module, any region"], ...oldPerks];

  return known.some((list) => list.join("\n") === perks.join("\n"));
}

export const sameName = (one: string, other: string) => one.trim().toLowerCase() === other.trim().toLowerCase();

// Whatever was stored, in the shape of today
function read(stored: unknown): PlanWords[] {
  const text = (value: unknown) => (typeof value === "string" ? value : "");

  return (Array.isArray(stored) ? stored : [])
    .filter((card): card is Record<string, unknown> => typeof card === "object" && card !== null)
    .map((card) => ({ name: text(card.name), note: text(card.note), action: text(card.action), perks: Array.isArray(card.perks) ? card.perks.map(text) : [] }))
    .filter((card) => card.name.trim() !== "");
}

const isEmpty = (card: PlanWords) => card.note.trim() === "" && card.action.trim() === "" && card.perks.every((perk) => perk.trim() === "");

// What the admin wrote for one plan, found by its name. Empty where the card follows the plan
function wordsOfPlan(cards: PlanWords[], plan: Plan, language: Language): PlanWords {
  const card = cards.find((one) => sameName(one.name, plan.name));

  return {
    name: plan.name,
    note: !card || oldNotes.includes(card.note.trim()) ? "" : card.note.trim(),
    action: !card || isOldAction(card.action.trim(), plan.name) ? "" : card.action.trim(),
    perks: !card || areOldPerks(card.perks, plan, language) ? [] : card.perks.map((perk) => perk.trim()).filter(Boolean),
  };
}

/** The stored words for the editor: only those the admin really wrote, and at the end the ones no plan has the name of. Those stand there until the admin takes them away, nobody else sees them. */
export function editableWords(stored: unknown, plans: Plan[], language: Language): PlanWords[] {
  const cards = read(stored);

  return [...plans.map((plan) => wordsOfPlan(cards, plan, language)), ...cards.filter((card) => !plans.some((plan) => sameName(plan.name, card.name)))].filter((card) => !isEmpty(card));
}

/** The cards the landing shows, for the plans that can be had now. */
export function cardsOf(words: LandingContent["pricing"], plans: Plan[], language: Language): PlanCard[] {
  const cards = read(words.plans);

  return plans.map((plan) => {
    const own = wordsOfPlan(cards, plan, language);

    return {
      id: plan.id,
      name: plan.name,
      cents: plan.cents,
      featured: plan.featured,
      note: own.note || plan.note?.[language] || "",
      action: own.action || (plan.id === freePlan ? words.free : words.choose.replace("{plan}", () => plan.name)),
      perks: own.perks.length > 0 ? own.perks : perksOf(plan, language),
    };
  });
}
