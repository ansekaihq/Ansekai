"use client";

import { createContext, use } from "react";

import { byPrice, freePlan, type Plan } from "@/lib/plans";

// Every living plan, also those nobody can buy anymore: accounts, gifts and requests still name them.
// They always come with the page and never from a state of their own, so a plan that was just made is known everywhere after a refresh
export const PlansContext = createContext<Plan[]>([]);

export const usePlans = () => use(PlansContext);

// What the admin can give, the cheapest first
export function useGivable() {
  return byPrice(usePlans()).filter((plan) => plan.id !== freePlan);
}
