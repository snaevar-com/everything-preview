"""Tiny inventory service."""
from dataclasses import dataclass, field
import asyncio

@dataclass
class Item:
    sku: str
    name: str
    qty: int = 0
    tags: list[str] = field(default_factory=list)

    def restock(self, amount: int) -> "Item":
        # Never allow negative stock
        if amount < 0:
            raise ValueError(f"bad amount: {amount}")
        self.qty += amount
        return self

async def main() -> None:
    items = [Item("A-1", "Widget", 3), Item("B-2", "Gadget", qty=10, tags=["new"])]
    for it in items:
        print(it.restock(5))
    await asyncio.sleep(0.1)

if __name__ == "__main__":
    asyncio.run(main())
