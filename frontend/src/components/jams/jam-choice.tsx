"use client";

import Image from "next/image";

import type { JamPlace } from "@/lib/jams";
import { placeText } from "@/lib/jams";
import { sceneOf, scenePicture } from "@/lib/jam-scenes";

import styles from "./jam-choice.module.css";

type JamChoiceProps = {
  name: string; // Of the radio group
  label: string;
  places: (JamPlace & { note?: string })[]; // A note stands in place of the limits
  none: { text: string; full: boolean }; // The plan, as the place without a jam. A full one can't be picked
  value: string | null;
  disabled?: boolean;
  onPick: (slug: string | null) => void;
};

// Which game jam a game is for: one place for each jam of the account, and the plan
export function JamChoice({ name, label, places, none, value, disabled = false, onPick }: JamChoiceProps) {
  return (
    <fieldset className={styles.choice} disabled={disabled}>
      <legend>{label}</legend>

      {places.map((place) => (
        <label key={place.slug}>
          <input type="radio" name={name} checked={value === place.slug} onChange={() => onPick(place.slug)} />
          <Image src={scenePicture(sceneOf(place), "-small")} width={144} height={96} sizes="5rem" alt="" />
          <span>
            <b>{place.name}</b>
            <small>{place.note ?? placeText(place.limits)}</small>
          </span>
          <i aria-hidden="true" />
        </label>
      ))}

      <label>
        <input type="radio" name={name} checked={value === null} disabled={none.full} onChange={() => onPick(null)} />
        <span>
          <b>No jam</b>
          <small>{none.text}</small>
        </span>
        <i aria-hidden="true" />
      </label>
    </fieldset>
  );
}
