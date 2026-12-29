"use client";

import { useEffect, useMemo, useRef, useState, type FormEvent, type ReactNode } from "react";

import { Arrow } from "@/components/ui/arrow";
import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { SwitchRow } from "@/components/ui/switch";
import type { Language } from "@/lib/i18n";
import { dollarsText, freePlan } from "@/lib/plans";

import { useAdmin } from "./admin-calls";
import styles from "./admin.module.css";
import type { AdminAnswer } from "./change";
import forms from "./forms.module.css";
import { Said } from "./forms";
import { PlanCodes, useJudgedCodes } from "./plan-codes";
import {
  budgetsOf,
  centsOfDraft,
  changesIn,
  copyOf,
  draftOf,
  environments,
  hasCodes,
  idOf,
  limitsOf,
  moved,
  places,
  pricesOf,
  sizeFields,
  wrongIn,
  type AdminPlan,
  type Draft,
  type Environment,
  type NumberField,
  type PlansAnswer,
  type PlanWords,
  type SizeField,
  type Unit,
  type Wrong,
} from "./plan-draft";
import own from "./plans.module.css";

type Refusal = { price?: string; plan?: string; field?: string; listed?: number; paddle?: number };
type Kept = AdminAnswer<PlansAnswer & Refusal>;

type PlanEditorProps = {
  plan: AdminPlan; // The one that changes, or the one a new plan is a copy of
  fresh: boolean;
  known: PlansAnswer;
  words: PlanWords;
  language: Language;
  onKept: (answer: PlansAnswer) => void;
  onMade: (id: string, answer: PlansAnswer) => void;
  onMoved: () => Promise<void>; // The plans changed since they were read: they are read again
  onCopy: () => void;
  onStop: () => void; // Asks first
  onBack: () => void;
  said: string; // What came of making it, a new plan stays open once it is saved
};

const unitsOf: Record<SizeField, Unit[]> = { storageBytes: ["GB", "TB", "MB"], maxFileBytes: ["GB", "MB"], cacheMemoryBytes: ["MB"], cacheDiskBytes: ["GB", "MB"] };

// Where the reason of the server stands when it is about one field
const fieldOfError: Record<string, keyof Wrong> = { invalid_id: "id", id_taken: "id", invalid_name: "name", name_taken: "name", invalid_note: "noteEn", invalid_cents: "cents" };

/** One plan with everything it has: made as a copy of another one, or changed as far as it still can be. */
export function PlanEditor({ plan, fresh, known, words, language, onKept, onMade, onMoved, onCopy, onStop, onBack, said }: PlanEditorProps) {
  const admin = useAdmin();
  const kept = useMemo(() => (fresh ? copyOf(plan) : draftOf(plan)), [fresh, plan]);
  const [draft, setDraft] = useState<Draft>(kept);
  const [base, setBase] = useState<Draft>(kept); // The plan the draft was typed on
  const [idTyped, setIdTyped] = useState(false); // Until then the short name follows the name
  const [environment, setEnvironment] = useState<Environment>(known.environment);
  const [checked, setChecked] = useState(false); // Fields are only marked after the first try to save
  const [refusedFields, setRefusedFields] = useState<Wrong>({});
  const [refusedCode, setRefusedCode] = useState<{ price: string; text: string } | null>(null);
  const [pending, setPending] = useState(false);
  const [message, setMessage] = useState<{ text: string; problem: boolean } | null>(!fresh && said ? { text: said, problem: false } : null);
  const [leaving, setLeaving] = useState(false);
  const top = useRef<HTMLHeadingElement>(null);
  const free = !fresh && plan.id === freePlan;
  const canCount = fresh || (!free && !plan.used); // The limits and the price can still change
  const cents = canCount ? centsOfDraft(draft) : plan.cents;
  const taken = known.plans.filter((one) => fresh || one.id !== plan.id).map((one) => one.name);
  const changes = changesIn(draft, kept);
  const judged = useJudgedCodes(draft, fresh ? null : plan, known.keys, cents, canCount, words, language);
  const wrong: Wrong = { ...(checked ? wrongIn(draft, fresh, canCount, taken, words, language) : {}), ...refusedFields };
  const changedCodes = environments.filter((one) => changes.codes[one]);
  const asks = fresh || changes.numbers || changedCodes.length > 0; // The words alone are saved without codes
  const changed = changes.words || changes.numbers || changedCodes.length > 0 || (fresh && draft.id !== "");

  // After a save, a switch or a change of somebody else the plan is another one, what was typed on it stays
  if (base !== kept) {
    const next = moved(draft, base, kept);

    setBase(kept);
    setDraft(canCount ? next : { ...next, numbers: kept.numbers, units: kept.units });
  }

  useEffect(() => {
    window.scrollTo({ top: 0 });
    top.current?.focus({ preventScroll: true });
  }, []);

  function change(part: Partial<Draft>, fields: (keyof Wrong)[] = []) {
    setDraft((current) => ({ ...current, ...part }));
    setRefusedFields((current) => Object.fromEntries(Object.entries(current).filter(([field]) => !fields.includes(field as keyof Wrong))));
    setMessage(null);
  }

  const setNumber = (field: NumberField, text: string) => change({ numbers: { ...draft.numbers, [field]: text } }, [field]);

  // The reason of the server at the place it is about, the rest beside the button
  async function refuse(answer: AdminAnswer<Refusal>) {
    if (answer.cancelled) {
      setMessage(null);
      return;
    }

    const body = answer.body;
    const code = body?.error ?? "";

    // Somebody else was faster, or somebody took the plan. It is read again, what was typed stays, and the next save asks anew
    if (code === "plans_changed" || code === "plan_used") {
      await onMoved();
    }

    const text =
      code === "price_differs" && body?.listed !== undefined && body.paddle !== undefined
        ? words.look.differs.replace("{paddle}", () => dollarsText(body.paddle ?? 0, language)).replace("{plan}", () => dollarsText(body.listed ?? 0, language))
        : (words.errors[code] ?? words.failed).replace("{plan}", () => known.plans.find((one) => one.id === body?.plan)?.name ?? body?.plan ?? "");
    const field = code === "invalid_limits" ? (body?.field as NumberField | undefined) : fieldOfError[code];

    if (field && (field in draft.numbers || field in draft)) {
      setRefusedFields({ [field]: text });
    }

    if (body?.price) {
      const place = environments.find((one) => places.some((each) => draft.codes[one][each] === body.price));

      setRefusedCode({ price: body.price, text });
      setEnvironment(place ?? environment);
    }

    setMessage({ text: field || body?.price ? words.check : text, problem: true });
  }

  const naming = { name: draft.name.trim(), note: { en: draft.noteEn.trim(), tr: draft.noteTr.trim() }, featured: draft.featured };

  async function make() {
    const prices = Object.fromEntries(environments.filter((one) => hasCodes(draft.codes[one])).map((one) => [one, pricesOf(draft.codes[one])]));
    const answer: Kept = await admin.post("/api/admin/plans/create", {
      revision: known.revision,
      plan: { id: draft.id, ...naming, cents: centsOfDraft(draft), sold: draft.sold, limits: limitsOf(draft), budgets: budgetsOf(draft) },
      ...(Object.keys(prices).length > 0 ? { prices } : {}),
    });

    if (answer.ok && answer.body) {
      onMade(draft.id, answer.body);
    } else {
      await refuse(answer);
    }
  }

  // Everything that needs the codes goes at once and first: closing their question leaves the plan as it was
  async function keep() {
    const steps: { path: string; body: object }[] = [
      ...(asks
        ? [
            {
              path: "save",
              body: {
                revision: known.revision,
                id: plan.id,
                ...(changes.numbers ? { limits: limitsOf(draft), cents: centsOfDraft(draft), budgets: budgetsOf(draft) } : {}),
                ...(changedCodes.length > 0 ? { prices: Object.fromEntries(changedCodes.map((one) => [one, pricesOf(draft.codes[one])])) } : {}),
              },
            },
          ]
        : []),
      ...(changes.words ? [{ path: "change", body: { id: plan.id, ...naming } }] : []),
    ];

    for (const { path, body } of steps) {
      const answer: Kept = await admin.post(`/api/admin/plans/${path}`, body);

      if (!answer.ok || !answer.body) {
        await refuse(answer);
        return;
      }

      onKept(answer.body);
    }

    setMessage({ text: words.saved, problem: false });
  }

  async function save(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();

    const form = event.currentTarget;
    const badCode = environments.find((one) => (fresh || changes.codes[one]) && places.some((place) => judged[one][place]?.tone === "bad"));

    setChecked(true);
    setRefusedFields({});
    setRefusedCode(null);

    if (Object.keys(wrongIn(draft, fresh, canCount, taken, words, language)).length > 0 || badCode) {
      setMessage({ text: words.check, problem: true });
      setEnvironment(badCode && !places.some((place) => judged[environment][place]?.tone === "bad") ? badCode : environment);
      window.setTimeout(() => form.querySelector<HTMLInputElement>('[data-wrong="true"] input')?.focus(), 0);
      return;
    }

    setPending(true);
    setMessage(null);
    await (fresh ? make() : keep());
    setPending(false);
  }

  // Switches work at once like everywhere in the panel, what is typed beside them stays
  async function turn(path: "sell" | "trial", body: object) {
    setPending(true);
    setMessage(null);

    const answer: Kept = await admin.post(`/api/admin/plans/${path}`, body);

    if (answer.ok && answer.body) {
      onKept(answer.body);
    } else {
      await refuse(answer);
    }

    setPending(false);
  }

  function row(field: keyof Wrong, input: ReactNode, unit?: ReactNode) {
    return (
      <label key={field} className={forms.field} data-wrong={Boolean(wrong[field])}>
        <span>{words.fields[field]}</span>
        {unit ? (
          <span className={forms.box}>
            {input}
            {unit}
          </span>
        ) : (
          input
        )}
        {wrong[field] && (
          <small className={forms.wrong} role="alert">
            {wrong[field]}
          </small>
        )}
      </label>
    );
  }

  function number(field: NumberField, unit?: string, placeholder?: string) {
    const size = (sizeFields as string[]).includes(field) ? (field as SizeField) : null;
    const closed = !canCount;
    const units = size ? unitsOf[size] : [];
    const next = size ? units[(units.indexOf(draft.units[size]) + 1) % units.length] : "MB";

    return row(
      field,
      <input type="text" inputMode="decimal" autoComplete="off" maxLength={16} placeholder={placeholder} disabled={closed} aria-invalid={Boolean(wrong[field]) || undefined} value={draft.numbers[field]} onChange={(event) => setNumber(field, event.target.value)} />,
      size && !closed && units.length > 1 ? (
        <button className={forms.unit} type="button" title={words.otherUnit.replace("{unit}", next)} aria-label={`${draft.units[size]}. ${words.otherUnit.replace("{unit}", next)}`} onClick={() => change({ units: { ...draft.units, [size]: next } }, [field])}>
          {draft.units[size]}
        </button>
      ) : (
        <i>{size ? draft.units[size] : unit}</i>
      ),
    );
  }

  const back = () => (changed ? setLeaving(true) : onBack());

  return (
    <form className={own.editor} onSubmit={(event) => void save(event)} noValidate>
      <button className={own.back} type="button" onClick={back}>
        <Arrow />
        {words.back}
      </button>
      <h1 ref={top} className={styles.title} tabIndex={-1}>
        {draft.name.trim() || (fresh ? words.new : plan.name)}
      </h1>
      <p className={styles.lead}>{fresh ? words.newLead.replace("{name}", () => plan.name) : canCount ? words.editLead : words.usedLead}</p>

      <section className={forms.card}>
        <h2>{words.groups.name}</h2>
        <div className={forms.three}>
          {row(
            "name",
            <input
              type="text"
              autoComplete="off"
              maxLength={24}
              disabled={free}
              aria-invalid={Boolean(wrong.name) || undefined}
              value={draft.name}
              onChange={(event) => change({ name: event.target.value, ...(fresh && !idTyped ? { id: idOf(event.target.value) } : {}) }, ["name", ...(fresh && !idTyped ? (["id"] as const) : [])])}
            />,
          )}
          {free
            ? row("cents", <input type="text" disabled value="0" />, <i>{words.units.month}</i>)
            : number("cents", words.units.month)}
          {row(
            "id",
            <input
              type="text"
              autoComplete="off"
              autoCapitalize="none"
              spellCheck={false}
              maxLength={24}
              disabled={!fresh}
              aria-invalid={Boolean(wrong.id) || undefined}
              value={draft.id}
              onChange={(event) => {
                setIdTyped(event.target.value !== "");
                change({ id: event.target.value.toLowerCase() }, ["id"]);
              }}
            />,
            <i>{words.units.stays}</i>,
          )}
        </div>
        <div className={forms.two}>
          {(["noteEn", "noteTr"] as const).map((note) =>
            row(note, <input type="text" autoComplete="off" maxLength={80} lang={note === "noteEn" ? "en" : "tr"} aria-invalid={Boolean(wrong[note]) || undefined} value={draft[note]} onChange={(event) => change({ [note]: event.target.value }, [note])} />),
          )}
        </div>

        {fresh && <SwitchRow label={words.sold} text={words.soldText} checked={draft.sold} onChange={(sold) => change({ sold })} />}
        {!fresh && !free && <SwitchRow label={words.sold} text={words.soldText} checked={plan.sold} onChange={(on) => !pending && (on ? void turn("sell", { revision: known.revision, id: plan.id }) : onStop())} />}
        {!free && <SwitchRow label={words.featured} text={words.featuredText} checked={draft.featured} onChange={(featured) => change({ featured })} />}
      </section>

      <section className={forms.card}>
        <h2>{words.groups.games}</h2>
        <div className={forms.three}>
          {number("games", words.units.noLimit)}
          {number("storageBytes")}
          {number("maxFileBytes")}
          {number("cacheMemoryBytes")}
          {number("cacheDiskBytes")}
          {number("includedCents", words.units.month)}
        </div>
      </section>

      <section className={forms.card}>
        <h2>{words.groups.loops}</h2>
        <div className={own.four}>
          {number("loops")}
          {number("tickRate", words.units.ticks)}
          {number("loopMs", words.units.ms)}
          {number("runs", words.units.millions)}
          {number("rooms")}
          {number("roomTickRate", words.units.ticks)}
          {number("roomMs", words.units.ms)}
          {number("roomRegions")}
        </div>
      </section>

      <section className={forms.card}>
        <h2>{words.groups.mails}</h2>
        <div className={forms.two}>
          {number("mailAccounts", words.units.perGame, "100")}
          {number("mailsADay", words.units.aDay)}
        </div>
      </section>

      {!free && (
        <PlanCodes
          draft={draft}
          plan={fresh ? null : plan}
          known={known}
          environment={environment}
          judged={judged}
          refused={refusedCode}
          words={words}
          language={language}
          pending={pending}
          onEnvironment={setEnvironment}
          onCode={(place, code) => {
            setRefusedCode(null);
            change({ codes: { ...draft.codes, [environment]: { ...draft.codes[environment], [place]: code } } });
          }}
          onTake={(price) => setNumber("cents", String(price / 100))}
          onTrial={(on) => void turn("trial", { id: plan.id, on })}
        />
      )}

      <div className={own.bar}>
        {message ? (
          <Said text={message.text} problem={message.problem} />
        ) : (
          <span className={forms.said}>{!changed ? words.unchanged : asks && admin.gate ? words.asksOnce : words.asksNothing}</span>
        )}
        <span className={forms.acts}>
          {!fresh && !canCount && !free && known.plans.length < known.most && (
            <button className={forms.quiet} type="button" disabled={pending} onClick={() => (changed ? setLeaving(true) : onCopy())}>
              {words.copy}
            </button>
          )}
          <button className={forms.quiet} type="button" disabled={pending} onClick={back}>
            {words.cancel}
          </button>
          <button className={forms.dark} type="submit" disabled={pending || !changed}>
            {pending ? words.saving : words.save}
          </button>
        </span>
      </div>

      {leaving && <ConfirmDialog title={words.leaveTitle} text={words.leaveText} action={words.leave} cancel={words.stay} onClose={() => setLeaving(false)} onConfirm={onBack} />}
    </form>
  );
}
